#include "reskate/modding/project.hpp"

#include "reskate/sdk/ebx.hpp"
#include "reskate/sdk/initfs.hpp"
#include "reskate/sdk/sdk.hpp"

#include <windows.h>
#include <bcrypt.h>

#include <algorithm>
#include <array>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string_view>

namespace reskate::modding {
namespace {

constexpr std::string_view magic = "RSPROJT1";
constexpr std::string_view frosty_magic{"FROSTY\0\0", 8};
constexpr std::uint32_t first_frosty_version = 9;
constexpr std::uint32_t last_frosty_version = 17;
constexpr std::uint32_t legacy_format_version = 1;
constexpr std::uint32_t current_format_version = 2;
constexpr std::uint32_t initfs_format_version = 3;
constexpr std::size_t header_lists_size = 44;
constexpr std::size_t partition_size = 16;
constexpr std::uint32_t added_resource_flag = 0x100;

char lowercase_ascii(char byte) {
    return byte >= 'A' && byte <= 'Z' ? static_cast<char>(byte + ('a' - 'A')) : byte;
}

class Reader {
public:
    explicit Reader(const std::filesystem::path& path) : input_(path, std::ios::binary | std::ios::ate) {
        const auto size = input_.tellg();
        if (size < 0) {
            throw std::runtime_error("Could not open the project file.");
        }
        size_ = remaining_ = static_cast<std::uint64_t>(size);
        input_.seekg(0);
    }

    void read(std::span<char> output) {
        require(output.size());
        if (output.empty()) {
            return;
        }
        if (!input_.read(output.data(), static_cast<std::streamsize>(output.size()))) {
            throw std::runtime_error("Could not read the project file.");
        }
        remaining_ -= output.size();
    }

    void require(std::uint64_t size) const {
        if (size > remaining_ || size > static_cast<std::uint64_t>(std::numeric_limits<std::streamsize>::max()) ||
            size > std::numeric_limits<std::size_t>::max()) {
            throw std::runtime_error("Truncated project file or invalid field length.");
        }
    }

    std::uint64_t integer(unsigned width = 4) {
        std::array<char, 8> bytes{};
        read(std::span(bytes).first(width));
        std::uint64_t value = 0;
        for (unsigned i = 0; i < width; ++i) {
            value |= std::uint64_t{static_cast<unsigned char>(bytes[i])} << (8 * i);
        }
        return value;
    }

    std::string text() {
        const auto size = integer();
        require(size);
        std::string value(static_cast<std::size_t>(size), '\0');
        read(value);
        return value;
    }

    std::string c_string() {
        std::string value;
        for (auto byte = integer(1); byte != 0; byte = integer(1)) {
            value.push_back(static_cast<char>(byte));
        }
        return value;
    }

    EditBytes payload(std::uint64_t size) {
        require(size);
        auto bytes = std::make_shared<std::vector<char>>(static_cast<std::size_t>(size));
        read(*bytes);
        return bytes;
    }

    std::vector<std::string> text_list() {
        const auto count = integer();
        require(count * 4);
        std::vector<std::string> entries;
        for (std::uint64_t i = 0; i < count; ++i) {
            entries.push_back(text());
        }
        return entries;
    }

    void zeros(std::size_t count) {
        std::array<char, header_lists_size> bytes{};
        const auto field = std::span(bytes).first(count);
        read(field);
        if (std::ranges::any_of(field, [](char byte) { return byte != 0; })) {
            throw std::runtime_error("This project contains metadata outside the supported EBX replacement format.");
        }
    }

    std::uint64_t remaining() const { return remaining_; }

    void skip(std::uint64_t size) {
        require(size);
        if (!input_.seekg(static_cast<std::streamoff>(size), std::ios::cur)) {
            throw std::runtime_error("Could not seek in the input file.");
        }
        remaining_ -= size;
    }

    void limit(std::uint64_t size) {
        require(size);
        remaining_ = size;
    }

    void seek(std::uint64_t offset) {
        if (offset > size_ || !input_.seekg(static_cast<std::streamoff>(offset))) {
            throw std::runtime_error("Could not seek in the input file.");
        }
        remaining_ = size_ - offset;
    }

private:
    std::uint64_t size_ = 0;
    std::ifstream input_;
    std::uint64_t remaining_ = 0;
};

core::Result<EbxProject> read_frosty_project(Reader& reader) {
    const auto version = reader.integer();
    if (version < first_frosty_version || version > last_frosty_version) {
        return core::Status::Error("Unsupported Frosty project version. Expected versions 9 through 17.");
    }
    auto profile = reader.c_string();
    std::ranges::transform(profile, profile.begin(), lowercase_ascii);
    if (profile != "skate") {
        return core::Status::Error("Expected a Frosty project for Skate.");
    }
    reader.integer(8); // Creation timestamp.
    reader.integer(8); // Modification timestamp.

    EbxProject project;
    project.head = static_cast<std::uint32_t>(reader.integer());
    for (auto* field : {&project.title, &project.author, &project.category,
                       &project.version, &project.description}) {
        *field = reader.c_string();
    }
    // One icon length, four screenshot lengths, then five added-resource counts.
    reader.zeros(40);
    const auto count = reader.integer();
    for (std::uint64_t i = 0; i < count; ++i) {
        auto name = reader.c_string();
        if (reader.integer() != 0) {
            return core::Status::Error("Frosty import does not yet support linked assets.");
        }
        ProjectEdit edit;
        const auto read_bundles = [&] {
            const auto bundle_count = reader.integer();
            for (std::uint64_t bundle = 0; bundle < bundle_count; ++bundle) {
                edit.bundles.push_back(reader.c_string());
            }
        };
        if (version >= 13) {
            read_bundles();
        }
        if (reader.integer(1) != 1 || reader.integer(1) != 0 ||
            (version >= 12 && !reader.c_string().empty()) ||
            (version >= 13 && reader.integer(1) != 0)) {
            return core::Status::Error("Expected a regular Frosty EBX replacement without custom metadata.");
        }
        if (version < 13) {
            read_bundles();
        }
        edit.bytes = reader.payload(reader.integer());
        const auto guid = sdk::read_ebx_partition_guid(*edit.bytes);
        if (!guid) {
            return guid.status();
        }
        if (name.empty() || !project.edits.try_emplace(std::move(name), std::move(edit)).second) {
            return core::Status::Error("Empty or duplicate EBX replacement name.");
        }
    }
    if (reader.integer() != 0 || reader.integer() != 0) {
        return core::Status::Error("Frosty project contains unsupported RES or chunk data.");
    }
    const auto action_count = reader.integer();
    // Frosty writes a legacy handler record even when no legacy files were edited.
    if ((action_count != 0 &&
         (action_count != 1 || reader.c_string() != "legacy" || reader.integer() != 0)) ||
        reader.remaining()) {
        return core::Status::Error("Frosty project contains unsupported custom action data.");
    }
    return project;
}

void write_integer(std::ostream& output, std::uint64_t value, unsigned width = 4) {
    for (unsigned i = 0; i < width; ++i) {
        output.put(static_cast<char>((value >> (8 * i)) & 0xff));
    }
}

void write_count(std::ostream& output, std::size_t size) {
    if (size > std::numeric_limits<std::uint32_t>::max()) {
        throw std::runtime_error("Project field exceeds the format limit.");
    }
    write_integer(output, size);
}

void write_text(std::ostream& output, std::string_view value) {
    write_count(output, value.size());
    output.write(value.data(), static_cast<std::streamsize>(value.size()));
}

void write_zeros(std::ostream& output, std::size_t size) {
    constexpr std::array<char, header_lists_size> zeros{};
    output.write(zeros.data(), static_cast<std::streamsize>(size));
}

void write_text_list(std::ostream& output, const std::vector<std::string>& entries) {
    write_count(output, entries.size());
    for (const auto& entry : entries) {
        write_text(output, entry);
    }
}

void write_resource(std::ostream& output, ProjectResourceKind kind,
                    std::string_view name, const ProjectEdit& edit) {
    if (name.empty() || !edit.bytes) {
        throw std::runtime_error("Project contains an incomplete resource.");
    }
    write_integer(output, static_cast<std::uint32_t>(kind) | (edit.added ? added_resource_flag : 0));
    write_text(output, name);
    write_text(output, edit.user_data);
    write_integer(output, edit.res_type);
    write_integer(output, edit.res_id, 8);
    write_integer(output, edit.res_metadata.size(), 8);
    if (!edit.res_metadata.empty()) {
        output.write(edit.res_metadata.data(), static_cast<std::streamsize>(edit.res_metadata.size()));
    }
    if (kind == ProjectResourceKind::Ebx) {
        const auto guid = sdk::read_ebx_partition_guid(*edit.bytes);
        if (!guid) {
            throw std::runtime_error(guid.status().message);
        }
        output.write(guid.value().data(), guid.value().size());
    } else {
        write_zeros(output, partition_size);
    }
    output.write(edit.chunk_metadata.data(), edit.chunk_metadata.size());
    write_integer(output, edit.first_mip);
    write_text_list(output, edit.bundles);
    write_text_list(output, edit.superbundles);
    write_text_list(output, edit.links);
    write_integer(output, 0, 1);
    write_integer(output, edit.bytes->size(), 8);
    if (!edit.bytes->empty()) {
        output.write(edit.bytes->data(), static_cast<std::streamsize>(edit.bytes->size()));
    }
}

void write_project(std::ostream& output, const EbxProject& project) {
    output.write(magic.data(), magic.size());
    write_integer(output, project.initfs_edits.empty() ? current_format_version : initfs_format_version);
    write_text(output, "Skate");
    write_integer(output, project.head);
    for (const auto* field : {&project.title, &project.author, &project.category,
                              &project.version, &project.description}) {
        write_text(output, *field);
    }
    write_zeros(output, header_lists_size);
    write_count(output, project.edits.size() + project.other_resources.size());
    for (const auto& [name, edit] : project.edits) {
        write_resource(output, ProjectResourceKind::Ebx, name, edit);
    }
    for (const auto& [key, edit] : project.other_resources) {
        const auto& [kind, name] = key;
        if (kind != ProjectResourceKind::Res && kind != ProjectResourceKind::Chunk) {
            throw std::runtime_error("Invalid RES or chunk resource kind.");
        }
        write_resource(output, kind, name, edit);
    }
    if (!project.initfs_edits.empty()) {
        write_count(output, project.initfs_edits.size());
        auto available = sdk::max_initfs_archive_size;
        for (const auto& [name, payload] : project.initfs_edits) {
            if (name.empty() || name.find('\0') != std::string::npos || payload.size() > available) {
                throw std::runtime_error("Invalid InitFS edit name or total replacement size exceeds 64 MiB.");
            }
            available -= payload.size();
            write_text(output, name);
            write_count(output, payload.size());
            if (!payload.empty()) {
                output.write(reinterpret_cast<const char*>(payload.data()),
                             static_cast<std::streamsize>(payload.size()));
            }
        }
    }
}

void write_c_string(std::ostream& output, std::string_view text) {
    if (text.find('\0') != std::string_view::npos) {
        throw std::runtime_error("FBMOD text fields cannot contain embedded NUL bytes.");
    }
    output << text << '\0';
}

std::uint32_t bundle_hash(std::string_view name) {
    std::uint32_t hash = 5381;
    for (const auto byte : name) {
        hash = (hash * 33) ^ static_cast<unsigned char>(lowercase_ascii(byte));
    }
    return hash;
}

using FbmodEdits = std::map<std::pair<ProjectResourceKind, std::string>, const ProjectEdit*>;
using PayloadDigest = std::array<unsigned char, 20>;

PayloadDigest write_cas_payload(std::ostream& output, const std::vector<char>& bytes) {
    // Raw CAS blocks are supported by the reference compiler and need no encoder.
    constexpr std::size_t block_size = 64 * 1024;
    struct Hash {
        BCRYPT_HASH_HANDLE handle = nullptr;
        ~Hash() {
            if (handle) {
                BCryptDestroyHash(handle);
            }
        }
    } hash;
    if (!BCRYPT_SUCCESS(BCryptCreateHash(BCRYPT_SHA1_ALG_HANDLE, &hash.handle, nullptr, 0, nullptr, 0, 0))) {
        throw std::runtime_error("Could not initialize the FBMOD payload checksum.");
    }
    for (std::size_t offset = 0; offset < bytes.size(); offset += block_size) {
        const auto size = std::min(block_size, bytes.size() - offset);
        std::array<unsigned char, 8> header{0, static_cast<unsigned char>(size >> 16),
            static_cast<unsigned char>(size >> 8), static_cast<unsigned char>(size),
            0, static_cast<unsigned char>(0x70 | (size >> 16)),
            static_cast<unsigned char>(size >> 8), static_cast<unsigned char>(size)};
        const auto* block = bytes.data() + offset;
        if (!BCRYPT_SUCCESS(BCryptHashData(hash.handle, header.data(), static_cast<ULONG>(header.size()), 0)) ||
            !BCRYPT_SUCCESS(BCryptHashData(hash.handle,
                reinterpret_cast<unsigned char*>(const_cast<char*>(block)), static_cast<ULONG>(size), 0))) {
            throw std::runtime_error("Could not checksum the FBMOD payload.");
        }
        output.write(reinterpret_cast<const char*>(header.data()), header.size());
        output.write(block, static_cast<std::streamsize>(size));
    }
    PayloadDigest digest{};
    if (!BCRYPT_SUCCESS(BCryptFinishHash(hash.handle, digest.data(), static_cast<ULONG>(digest.size()), 0))) {
        throw std::runtime_error("Could not finalize the FBMOD payload checksum.");
    }
    return digest;
}

void write_fbmod(std::ostream& output, const EbxProject& project, std::uint32_t head,
                 const FbmodEdits& edits) {
    output.write("FROSTY\0\1", 8);
    write_integer(output, 6);
    const auto table_pointer = output.tellp();
    write_integer(output, 0, 8); // Filled once the resource table has been written.
    write_count(output, edits.size());
    output.put(5);
    output << "Skate";
    write_integer(output, head);
    for (const auto* field : {&project.title, &project.author, &project.category,
                              &project.version, &project.description}) {
        write_c_string(output, *field);
    }
    write_c_string(output, ""); // Link.
    constexpr std::array<std::string_view, 5> images{"Icon", "Screenshot0", "Screenshot1",
                                                    "Screenshot2", "Screenshot3"};
    write_count(output, images.size() + edits.size());
    for (const auto image : images) {
        output.put(0); // Embedded resource.
        write_integer(output, std::numeric_limits<std::uint32_t>::max()); // No payload.
        write_c_string(output, image);
        write_integer(output, 0); // Bundle count.
    }
    std::vector<std::streampos> digest_positions;
    digest_positions.reserve(edits.size());
    for (const auto& [key, edit] : edits) {
        const auto& [kind, name] = key;
        output.put(static_cast<char>(kind));
        write_count(output, digest_positions.size()); // Payload index.
        write_c_string(output, name);
        digest_positions.push_back(output.tellp());
        write_zeros(output, PayloadDigest{}.size());
        write_integer(output, edit->bytes->size(), 8);
        output.put(edit->added ? 8 : 0);
        write_integer(output, 0); // Handler.
        write_c_string(output, edit->user_data);
        write_count(output, edit->bundles.size());
        for (const auto& bundle : edit->bundles) {
            write_integer(output, bundle_hash(bundle));
        }
        if (kind == ProjectResourceKind::Res) {
            write_integer(output, edit->res_type);
            write_integer(output, edit->res_id, 8);
            write_count(output, edit->res_metadata.size());
            if (!edit->res_metadata.empty()) {
                output.write(edit->res_metadata.data(), static_cast<std::streamsize>(edit->res_metadata.size()));
            }
        } else if (kind == ProjectResourceKind::Chunk) {
            // Both formats store five little-endian words after the chunk GUID.
            const auto fields = std::span(edit->chunk_metadata).subspan(partition_size);
            output.write(fields.data(), fields.size());
            write_integer(output, edit->first_mip);
            write_count(output, edit->superbundles.size());
            for (auto superbundle : edit->superbundles) {
                std::ranges::transform(superbundle, superbundle.begin(), lowercase_ascii);
                if (superbundle != "win32/items") {
                    throw std::runtime_error("No verified FBMOD bundle hash for chunk superbundle: " + superbundle);
                }
                write_integer(output, 0x1c3e4bdd); // Reference Studio's mapping for win32/items.
            }
        }
    }
    const auto table_offset = output.tellp();
    output.seekp(table_pointer);
    write_integer(output, static_cast<std::uint64_t>(table_offset), 8);
    output.seekp(table_offset);
    for (std::size_t index = 0; index < edits.size(); ++index) {
        write_zeros(output, 16);
    }
    const auto payload_start = output.tellp();
    std::size_t index = 0;
    for (const auto& entry : edits) {
        const auto start = output.tellp();
        const auto digest = write_cas_payload(output, *entry.second->bytes);
        const auto end = output.tellp();
        output.seekp(digest_positions[index]);
        output.write(reinterpret_cast<const char*>(digest.data()), digest.size());
        output.seekp(table_offset + static_cast<std::streamoff>(16 * index));
        write_integer(output, static_cast<std::uint64_t>(start - payload_start), 8);
        write_integer(output, static_cast<std::uint64_t>(end - start), 8);
        output.seekp(end);
        ++index;
    }
}

struct TemporaryFile {
    std::array<wchar_t, MAX_PATH> path{};
    ~TemporaryFile() {
        if (path[0]) {
            DeleteFileW(path.data());
        }
    }
};

template <typename Write>
core::Status write_atomically(const std::filesystem::path& path, Write write) {
    const auto destination = std::filesystem::absolute(path);
    TemporaryFile temporary;
    if (!GetTempFileNameW(destination.parent_path().c_str(), L"rsp", 0, temporary.path.data())) {
        return core::Status::Error("Could not create a temporary output file.");
    }
    std::ofstream output(std::filesystem::path(temporary.path.data()), std::ios::binary);
    output.exceptions(std::ios::failbit | std::ios::badbit);
    write(output);
    output.close();
    if (!MoveFileExW(temporary.path.data(), destination.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        return core::Status::Error("Could not replace the destination file.");
    }
    temporary.path[0] = L'\0';
    return core::Status::Ok();
}

using ModTarget = std::pair<ProjectResourceKind, std::string>;

struct FileRange {
    std::uint64_t offset;
    std::uint64_t size;
};

struct ModResource {
    FileRange payload;
    FileRange metadata;
};

std::multimap<ModTarget, ModResource> read_mod_targets(Reader& reader) {
    const auto file_size = reader.remaining();
    std::array<char, 8> signature{};
    reader.read(signature);
    if (std::string_view(signature.data(), signature.size()) != std::string_view("FROSTY\0\1", 8) ||
        reader.integer() != 6) {
        throw std::runtime_error("Expected a Frosty v6 FBMOD.");
    }
    const auto table_offset = reader.integer(8);
    const auto payload_count = reader.integer();
    constexpr std::uint64_t header_size = 24;
    if (table_offset < header_size || table_offset > file_size ||
        payload_count * 16 > file_size - table_offset) {
        throw std::runtime_error("Invalid FBMOD payload table.");
    }
    reader.limit(table_offset - header_size);
    reader.skip(reader.integer(1)); // Profile.
    reader.skip(4); // Head.
    for (int field = 0; field < 6; ++field) {
        reader.c_string();
    }
    const auto resource_count = reader.integer();
    reader.require(resource_count * 10); // Minimum record length.
    std::multimap<ModTarget, ModResource> targets;
    constexpr auto no_payload = std::numeric_limits<std::uint32_t>::max();
    for (std::uint64_t index = 0; index < resource_count; ++index) {
        const auto kind = reader.integer(1);
        const auto payload = reader.integer();
        auto name = reader.c_string();
        if (kind == 0 && payload == no_payload) {
            reader.skip(reader.integer() * 4);
            continue;
        }
        if (kind < 1 || kind > 3 || payload >= payload_count || name.empty()) {
            throw std::runtime_error("Unsupported FBMOD resource record.");
        }
        reader.skip(PayloadDigest{}.size());
        const auto metadata_start = table_offset - reader.remaining();
        reader.skip(8 + 1 + 4); // Original size, flags, handler.
        reader.c_string(); // User data.
        reader.skip(reader.integer() * 4); // Bundle hashes.
        if (kind == 2) {
            reader.skip(4 + 8); // RES type and RID.
            reader.skip(reader.integer()); // RES metadata.
        } else if (kind == 3) {
            reader.skip(24); // Chunk range fields and first mip.
            reader.skip(reader.integer() * 4); // Superbundle hashes.
        }
        std::ranges::transform(name, name.begin(), lowercase_ascii);
        const auto metadata_size = table_offset - reader.remaining() - metadata_start;
        targets.emplace(ModTarget{static_cast<ProjectResourceKind>(kind), std::move(name)},
                        ModResource{{payload, 0}, {metadata_start, metadata_size}});
    }
    if (reader.remaining() != 0) {
        throw std::runtime_error("Unexpected data before the FBMOD payload table.");
    }
    const auto payload_start = table_offset + payload_count * 16;
    const auto data_size = file_size - payload_start;
    for (auto& [target, resource] : targets) {
        auto& range = resource.payload;
        reader.seek(table_offset + range.offset * 16);
        const auto offset = reader.integer(8);
        const auto size = reader.integer(8);
        if (offset > data_size || size > data_size - offset) {
            throw std::runtime_error("Invalid FBMOD payload range for " + target.second + ".");
        }
        range = {payload_start + offset, size};
    }
    return targets;
}

bool same_bytes(Reader& first, FileRange a, Reader& second, FileRange b) {
    if (a.size != b.size) {
        return false;
    }
    std::array<char, 16 * 1024> a_bytes, b_bytes;
    while (a.size != 0) {
        const auto count = static_cast<std::size_t>(std::min<std::uint64_t>(a.size, a_bytes.size()));
        const auto a_block = std::span(a_bytes).first(count);
        const auto b_block = std::span(b_bytes).first(count);
        first.seek(a.offset);
        first.read(a_block);
        second.seek(b.offset);
        second.read(b_block);
        if (!std::ranges::equal(a_block, b_block)) {
            return false;
        }
        a.offset += count;
        b.offset += count;
        a.size -= count;
    }
    return true;
}

}  // namespace

core::Result<std::vector<ModOverlap>> find_mod_overlaps(
    const std::vector<std::filesystem::path>& paths) {
    std::vector<Reader> readers;
    readers.reserve(paths.size());
    std::map<ModTarget, std::vector<std::pair<std::size_t, ModResource>>> owners;
    for (std::size_t index = 0; index < paths.size(); ++index) {
        try {
            readers.emplace_back(paths[index]);
            for (const auto& [target, resource] : read_mod_targets(readers.back())) {
                owners[target].emplace_back(index, resource);
            }
        } catch (const std::runtime_error& error) {
            return core::Status::Error("FBMOD input " + std::to_string(index + 1) + ": " + error.what());
        }
    }
    std::vector<ModOverlap> overlaps;
    for (const auto& [target, entries] : owners) {
        const auto& [first_index, first_resource] = entries.front();
        if (first_index == entries.back().first) {
            continue;
        }
        ModOverlap overlap{target.first, target.second, {first_index}, true, true};
        for (const auto& [index, resource] : std::span(entries).subspan(1)) {
            if (overlap.mod_indices.back() != index) {
                overlap.mod_indices.push_back(index);
            }
            try {
                overlap.same_payload = overlap.same_payload &&
                    same_bytes(readers[first_index], first_resource.payload, readers[index], resource.payload);
                overlap.same_metadata = overlap.same_metadata &&
                    same_bytes(readers[first_index], first_resource.metadata, readers[index], resource.metadata);
            } catch (const std::runtime_error& error) {
                return core::Status::Error("Could not compare FBMOD resources for " + target.second +
                                           ": " + error.what());
            }
        }
        overlaps.push_back(std::move(overlap));
    }
    return overlaps;
}

core::Result<EbxProject> read_ebx_project(const std::filesystem::path& path) {
    try {
        Reader reader(path);
        std::array<char, magic.size()> signature{};
        reader.read(signature);
        const std::string_view file_magic(signature.data(), signature.size());
        if (file_magic == frosty_magic) {
            return read_frosty_project(reader);
        }
        if (file_magic != magic) {
            return core::Status::Error("Expected a ReSkate Studio project.");
        }
        const auto version = reader.integer();
        if (version < legacy_format_version || version > initfs_format_version) {
            return core::Status::Error("Unsupported ReSkate Studio project version.");
        }
        const bool has_v2_metadata = version >= current_format_version;
        if (reader.text() != "Skate") {
            return core::Status::Error("Expected a ReSkate Studio project for Skate.");
        }

        EbxProject project;
        project.head = static_cast<std::uint32_t>(reader.integer());
        for (auto* field : {&project.title, &project.author, &project.category,
                           &project.version, &project.description}) {
            *field = reader.text();
        }
        reader.zeros(header_lists_size);
        const auto count = reader.integer();
        for (std::uint64_t i = 0; i < count; ++i) {
            const auto flags = reader.integer();
            const auto kind = static_cast<ProjectResourceKind>(flags & ~std::uint64_t{added_resource_flag});
            if ((kind != ProjectResourceKind::Ebx && kind != ProjectResourceKind::Res &&
                 kind != ProjectResourceKind::Chunk) ||
                (!has_v2_metadata && flags != static_cast<std::uint32_t>(ProjectResourceKind::Ebx))) {
                return core::Status::Error("Unsupported project resource kind.");
            }
            auto name = reader.text();
            ProjectEdit edit;
            edit.added = (flags & added_resource_flag) != 0;
            edit.user_data = reader.text();
            edit.res_type = static_cast<std::uint32_t>(reader.integer());
            edit.res_id = reader.integer(8);
            const auto res_metadata_size = reader.integer(8);
            reader.require(res_metadata_size);
            edit.res_metadata.resize(static_cast<std::size_t>(res_metadata_size));
            reader.read(edit.res_metadata);
            std::array<char, partition_size> guid{};
            if (has_v2_metadata) {
                reader.read(guid);
            }
            reader.read(edit.chunk_metadata);
            edit.first_mip = static_cast<std::uint32_t>(reader.integer());
            edit.bundles = reader.text_list();
            edit.superbundles = reader.text_list();
            if (has_v2_metadata) {
                edit.links = reader.text_list();
                reader.zeros(1);
            }
            const auto size = reader.integer(8);
            if (name.empty()) {
                return core::Status::Error("Empty project resource name.");
            }
            if (kind == ProjectResourceKind::Ebx) {
                if (size > std::uint64_t{std::numeric_limits<std::uint32_t>::max()} + 8) {
                    return core::Status::Error("Invalid replacement EBX size.");
                }
                edit.bytes = reader.payload(size);
                const auto payload_guid = sdk::read_ebx_partition_guid(*edit.bytes);
                if (!payload_guid) {
                    return payload_guid.status();
                }
                if (has_v2_metadata && !std::ranges::equal(payload_guid.value(), guid)) {
                    return core::Status::Error("Project partition GUID differs from the EBX payload.");
                }
                if (!project.edits.try_emplace(std::move(name), std::move(edit)).second) {
                    return core::Status::Error("Duplicate EBX replacement name.");
                }
            } else {
                if (guid != decltype(guid){}) {
                    return core::Status::Error("Unexpected EBX partition GUID on a RES or chunk resource.");
                }
                edit.bytes = reader.payload(size);
                if (!project.other_resources.try_emplace(std::pair{kind, std::move(name)}, std::move(edit)).second) {
                    return core::Status::Error("Duplicate RES or chunk resource name.");
                }
            }
        }
        if (version == initfs_format_version) {
            const auto edit_count = reader.integer();
            reader.require(edit_count * 8);
            auto available = sdk::max_initfs_archive_size;
            for (std::uint64_t i = 0; i < edit_count; ++i) {
                auto name = reader.text();
                const auto size = reader.integer();
                if (name.empty() || name.find('\0') != std::string::npos || size > available) {
                    return core::Status::Error("Invalid InitFS edit name or total replacement size exceeds 64 MiB.");
                }
                reader.require(size);
                auto [edit, inserted] = project.initfs_edits.try_emplace(std::move(name));
                if (!inserted) {
                    return core::Status::Error("Duplicate InitFS replacement name.");
                }
                auto& payload = edit->second;
                payload.resize(static_cast<std::size_t>(size));
                reader.read({reinterpret_cast<char*>(payload.data()), payload.size()});
                available -= payload.size();
            }
        }
        if (reader.remaining()) {
            return core::Status::Error("Unexpected data after the last project resource.");
        }
        return project;
    } catch (const std::exception& error) {
        return core::Status::Error(error.what());
    }
}

core::Status write_ebx_project(const std::filesystem::path& path, const EbxProject& project) {
    try {
        return write_atomically(path, [&](auto& output) { write_project(output, project); });
    } catch (const std::exception& error) {
        return core::Status::Error(error.what());
    }
}

core::Status export_ebx_fbmod(const std::filesystem::path& path,
                             const std::filesystem::path& game_root, const EbxProject& project) {
    try {
        if (!project.initfs_edits.empty()) {
            return core::Status::Error("FBMOD export cannot include saved InitFS edits. Use initfs-stage-project.");
        }
        auto extension = path.extension().string();
        std::ranges::transform(extension, extension.begin(), lowercase_ascii);
        if (extension != ".fbmod") {
            return core::Status::Error("Choose an output path ending in .fbmod.");
        }
        if (project.edits.empty() && project.other_resources.empty()) {
            return core::Status::Error("FBMOD export requires at least one resource.");
        }
        FbmodEdits edits;
        const auto add_edit = [&](ProjectResourceKind kind, const std::string& project_name,
                                  const ProjectEdit& edit) {
            if (project_name.empty() || !edit.bytes) {
                throw std::runtime_error("Project contains an incomplete resource.");
            }
            auto name = project_name;
            std::ranges::replace(name, '\\', '/');
            std::ranges::transform(name, name.begin(), lowercase_ascii);
            if (!edits.try_emplace(std::pair{kind, name}, &edit).second) {
                throw std::runtime_error("Duplicate resource name after normalization: " + name);
            }
        };
        for (const auto& [name, edit] : project.edits) {
            add_edit(ProjectResourceKind::Ebx, name, edit);
        }
        for (const auto& [key, edit] : project.other_resources) {
            const auto& [kind, name] = key;
            if (kind != ProjectResourceKind::Res && kind != ProjectResourceKind::Chunk) {
                return core::Status::Error("Invalid RES or chunk resource kind.");
            }
            add_edit(kind, name, edit);
        }
        const auto layout = sdk::read_game_layout(game_root);
        if (!layout) {
            return layout.status();
        }
        if (layout.value().layout_kind() != sdk::BuildLayoutKind::PersistentCatalog) {
            return core::Status::Error("FBMOD export requires the persistent-catalog game layout.");
        }
        const auto head = layout.value().patch && layout.value().patch->head
            ? *layout.value().patch->head : layout.value().base.head.value_or(0);
        if (!head || (project.head && project.head != head)) {
            return core::Status::Error("Could not match the project to the installed game head.");
        }
        sdk::FrostbiteAssetManager manager;
        bool loaded_game = false;
        for (const auto& [key, edit] : edits) {
            const auto& [kind, name] = key;
            if (kind != ProjectResourceKind::Ebx) {
                continue;
            }
            const auto replacement_guid = sdk::read_ebx_partition_guid(*edit->bytes);
            if (!replacement_guid) {
                return replacement_guid.status();
            }
            if (edit->added) {
                continue;
            }
            if (!loaded_game) {
                const auto loaded = manager.load(game_root);
                if (!loaded.ok) {
                    return loaded;
                }
                loaded_game = true;
            }
            const auto original = manager.read_asset(sdk::AssetKind::Ebx, name);
            if (!original) {
                return original.status();
            }
            const auto original_guid = sdk::read_ebx_partition_guid(original.value().bytes);
            if (!original_guid) {
                return original_guid.status();
            }
            if (!std::ranges::equal(original_guid.value(), replacement_guid.value())) {
                return core::Status::Error("Replacement partition GUID differs from the installed EBX: " + name);
            }
        }
        return write_atomically(path, [&](auto& output) { write_fbmod(output, project, head, edits); });
    } catch (const std::exception& error) {
        return core::Status::Error(error.what());
    }
}

}  // namespace reskate::modding
