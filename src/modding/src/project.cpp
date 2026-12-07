#include "reskate/modding/project.hpp"

#include "reskate/sdk/ebx.hpp"

#include <windows.h>

#include <algorithm>
#include <array>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string_view>

namespace reskate::modding {
namespace {

constexpr std::string_view magic = "RSPROJT1";
constexpr std::uint32_t legacy_format_version = 1;
constexpr std::uint32_t current_format_version = 2;
// These fields are zero in the observed EBX-only documents. Reject populated
// fields so a read/save cycle cannot silently discard unsupported data.
constexpr std::size_t header_lists_size = 44;
constexpr std::size_t before_partition_size = 24;
constexpr std::size_t partition_size = 16;
constexpr std::size_t after_partition_size = 36;
constexpr std::size_t after_bundles_size = 4;
constexpr std::size_t v2_bundle_metadata_size = 5;

class Reader {
public:
    explicit Reader(const std::filesystem::path& path) : input_(path, std::ios::binary | std::ios::ate) {
        const auto size = input_.tellg();
        if (size < 0) {
            throw std::runtime_error("Could not open the project file.");
        }
        remaining_ = static_cast<std::uint64_t>(size);
        input_.seekg(0);
    }

    void read(std::span<char> output) {
        require(output.size());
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

    void zeros(std::size_t count) {
        std::array<char, header_lists_size> bytes{};
        const auto field = std::span(bytes).first(count);
        read(field);
        if (std::ranges::any_of(field, [](char byte) { return byte != 0; })) {
            throw std::runtime_error("This project contains metadata outside the supported EBX replacement format.");
        }
    }

    std::uint64_t remaining() const { return remaining_; }

private:
    std::ifstream input_;
    std::uint64_t remaining_ = 0;
};

std::span<const char> partition(std::span<const char> bytes) {
    const auto chunks = sdk::inspect_ebx(bytes);
    if (!chunks) {
        throw std::runtime_error(chunks.status().message);
    }
    const auto fixup = std::ranges::find(chunks.value(), "EFIX", &sdk::EbxChunk::tag);
    if (fixup == chunks.value().end() || fixup->size < partition_size) {
        throw std::runtime_error("The replacement EBX is missing its partition GUID.");
    }
    return bytes.subspan(fixup->offset, partition_size);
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

void write_project(std::ostream& output, const EbxProject& project) {
    output.write(magic.data(), magic.size());
    write_integer(output, current_format_version);
    write_text(output, "Skate");
    write_integer(output, project.head);
    for (const auto* field : {&project.title, &project.author, &project.category,
                              &project.version, &project.description}) {
        write_text(output, *field);
    }
    write_zeros(output, header_lists_size);
    write_count(output, project.edits.size());
    for (const auto& [name, edit] : project.edits) {
        if (name.empty() || !edit.bytes) {
            throw std::runtime_error("Project contains an incomplete EBX replacement.");
        }
        const auto guid = partition(*edit.bytes);
        write_integer(output, 1);
        write_text(output, name);
        write_zeros(output, before_partition_size);
        output.write(guid.data(), guid.size());
        write_zeros(output, after_partition_size);
        write_integer(output, std::numeric_limits<std::uint32_t>::max());
        write_count(output, edit.bundles.size());
        for (const auto& bundle : edit.bundles) {
            write_text(output, bundle);
        }
        write_zeros(output, after_bundles_size + v2_bundle_metadata_size);
        write_integer(output, edit.bytes->size(), 8);
        output.write(edit.bytes->data(), static_cast<std::streamsize>(edit.bytes->size()));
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

}  // namespace

core::Status validate_ebx_replacement(std::span<const char> bytes) {
    try {
        partition(bytes);
        return core::Status::Ok();
    } catch (const std::exception& error) {
        return core::Status::Error(error.what());
    }
}

core::Result<EbxProject> read_ebx_project(const std::filesystem::path& path) {
    try {
        Reader reader(path);
        std::array<char, magic.size()> signature{};
        reader.read(signature);
        if (std::string_view(signature.data(), signature.size()) != magic) {
            return core::Status::Error("Expected a ReSkate Studio project.");
        }
        const auto version = reader.integer();
        if (version != legacy_format_version && version != current_format_version) {
            return core::Status::Error("Unsupported ReSkate Studio project version.");
        }
        const bool has_v2_metadata = version == current_format_version;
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
            if (reader.integer() != 1) {
                return core::Status::Error("Only EBX replacement resources are supported.");
            }
            auto name = reader.text();
            reader.zeros(before_partition_size);
            std::array<char, partition_size> guid{};
            if (has_v2_metadata) {
                reader.read(guid);
            }
            reader.zeros(after_partition_size);
            if (reader.integer() != std::numeric_limits<std::uint32_t>::max()) {
                return core::Status::Error("Unsupported EBX replacement metadata.");
            }

            ProjectEdit edit;
            const auto bundle_count = reader.integer();
            for (std::uint64_t bundle = 0; bundle < bundle_count; ++bundle) {
                edit.bundles.push_back(reader.text());
            }
            reader.zeros(after_bundles_size);
            if (has_v2_metadata) {
                reader.zeros(v2_bundle_metadata_size);
            }
            const auto size = reader.integer(8);
            if (size > std::uint64_t{std::numeric_limits<std::uint32_t>::max()} + 8) {
                return core::Status::Error("Invalid replacement EBX size.");
            }
            reader.require(size);
            auto bytes = std::make_shared<std::vector<char>>(static_cast<std::size_t>(size));
            reader.read(*bytes);
            const auto payload_guid = partition(*bytes);
            if (has_v2_metadata && !std::ranges::equal(payload_guid, guid)) {
                return core::Status::Error("Project partition GUID differs from the EBX payload.");
            }
            edit.bytes = std::move(bytes);
            if (name.empty() || !project.edits.try_emplace(std::move(name), std::move(edit)).second) {
                return core::Status::Error("Empty or duplicate EBX replacement name.");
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
        const auto destination = std::filesystem::absolute(path);
        TemporaryFile temporary;
        if (!GetTempFileNameW(destination.parent_path().c_str(), L"rsp", 0, temporary.path.data())) {
            return core::Status::Error("Could not create a temporary project file.");
        }
        std::ofstream output(std::filesystem::path(temporary.path.data()), std::ios::binary);
        output.exceptions(std::ios::failbit | std::ios::badbit);
        write_project(output, project);
        output.close();
        if (!MoveFileExW(temporary.path.data(), destination.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            return core::Status::Error("Could not replace the destination project file.");
        }
        temporary.path[0] = L'\0';
        return core::Status::Ok();
    } catch (const std::exception& error) {
        return core::Status::Error(error.what());
    }
}

}  // namespace reskate::modding
