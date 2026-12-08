#include "reskate/sdk/initfs.hpp"

#include "dbobject.hpp"

#include <Windows.h>
#include <bcrypt.h>

#include <fstream>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

namespace reskate::sdk {
namespace {

using detail::FieldType;
constexpr std::size_t header_size = 0x22c;

InitFsKey read_game_key(const std::filesystem::path& executable) {
    std::ifstream input(executable, std::ios::binary);
    const auto read = [&input](auto& object) {
        if (!input.read(reinterpret_cast<char*>(&object), sizeof(object))) {
            throw std::runtime_error("could not read Skate.exe InitFS key metadata");
        }
    };
    IMAGE_DOS_HEADER dos{};
    read(dos);
    if (dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < sizeof(dos)) {
        throw std::runtime_error("invalid Skate.exe DOS header");
    }
    input.seekg(dos.e_lfanew);
    DWORD signature{};
    IMAGE_FILE_HEADER header{};
    read(signature);
    read(header);
    if (signature != IMAGE_NT_SIGNATURE || header.Machine != IMAGE_FILE_MACHINE_AMD64 ||
        header.NumberOfSections > 96) {
        throw std::runtime_error("unsupported Skate.exe PE header");
    }
    input.seekg(header.SizeOfOptionalHeader, std::ios::cur);
    std::vector<IMAGE_SECTION_HEADER> sections(header.NumberOfSections);
    for (auto& section : sections) {
        read(section);
    }
    const auto read_rva = [&](std::uint32_t rva, auto& object) {
        for (const auto& section : sections) {
            if (rva < section.VirtualAddress) continue;
            const auto offset = rva - section.VirtualAddress;
            if (offset > section.SizeOfRawData || sizeof(object) > section.SizeOfRawData - offset) continue;
            input.seekg(static_cast<std::streamoff>(section.PointerToRawData) + offset);
            read(object);
            return;
        }
        throw std::runtime_error("Skate.exe InitFS key metadata is outside the PE sections");
    };

    // The installed profile uses the same 16-byte value for the AES key and IV.
    // Check the instruction that references the key before using this profile.
    constexpr std::array<std::uint8_t, 18> reference{
        0xc5, 0xf8, 0x10, 0x05, 0xe7, 0x2b, 0xfd, 0x02, 0x8b,
        0x45, 0x18, 0x48, 0x8d, 0x0d, 0xdd, 0x2b, 0xfd, 0x02};
    auto actual = reference;
    read_rva(0x41bd5d9, actual);
    if (actual != reference) {
        throw std::runtime_error("Skate.exe does not match the supported InitFS key profile");
    }
    InitFsKey key{};
    read_rva(0x71901c8, key);
    return key;
}

std::string crypt(std::string_view input, const InitFsKey& key, bool encrypt) {
    if (!encrypt && (input.empty() || input.size() % key.size() != 0)) {
        throw std::runtime_error("invalid InitFS AES ciphertext size");
    }
    struct AesHandles {
        BCRYPT_ALG_HANDLE algorithm{};
        BCRYPT_KEY_HANDLE key{};

        ~AesHandles() {
            if (key) BCryptDestroyKey(key);
            if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0);
        }
    } handles;
    const auto require_success = [encrypt](NTSTATUS status) {
        if (status < 0) {
            throw std::runtime_error(encrypt ? "InitFS AES encryption failed" : "InitFS AES decryption failed");
        }
    };
    require_success(BCryptOpenAlgorithmProvider(&handles.algorithm, BCRYPT_AES_ALGORITHM, nullptr, 0));
    auto mode = BCRYPT_CHAIN_MODE_CBC;
    require_success(BCryptSetProperty(handles.algorithm, BCRYPT_CHAINING_MODE,
        reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(mode)), sizeof(BCRYPT_CHAIN_MODE_CBC), 0));

    auto key_bytes = key;
    require_success(BCryptGenerateSymmetricKey(handles.algorithm, &handles.key, nullptr, 0,
        key_bytes.data(), static_cast<ULONG>(key_bytes.size()), 0));
    auto iv = key;
    std::string output(input.size() + (encrypt ? key.size() : 0), '\0');
    ULONG written = 0;
    const auto transform = encrypt ? BCryptEncrypt : BCryptDecrypt;
    require_success(transform(handles.key,
        reinterpret_cast<PUCHAR>(const_cast<char*>(input.data())),
        static_cast<ULONG>(input.size()), nullptr, iv.data(), static_cast<ULONG>(iv.size()),
        reinterpret_cast<PUCHAR>(output.data()), static_cast<ULONG>(output.size()),
        &written, BCRYPT_BLOCK_PADDING));
    output.resize(written);
    return output;
}

detail::Field parse_file_list(std::string_view bytes) {
    auto root = detail::read_field(bytes);
    if (root.type != FieldType::List || !bytes.empty()) {
        throw std::runtime_error("invalid InitFS file list");
    }
    std::unordered_set<std::string_view> names;
    for (const auto& item : root.children) {
        const auto* file = item.find("$file");
        const auto* name = file ? file->find("name") : nullptr;
        const auto* payload = file ? file->find("payload") : nullptr;
        if (item.type != FieldType::Object || !file || file->type != FieldType::Object ||
            !name || name->type != FieldType::String || name->bytes.empty() ||
            !payload || payload->type != FieldType::Blob || !names.insert(name->bytes).second) {
            throw std::runtime_error("invalid or duplicate InitFS file entry");
        }
    }
    return root;
}

std::vector<InitFsEntry> parse_entries(std::string_view bytes) {
    const auto root = parse_file_list(bytes);
    std::vector<InitFsEntry> entries;
    entries.reserve(root.children.size());
    for (const auto& item : root.children) {
        const auto& file = *item.find("$file");
        const auto name = file.find("name")->bytes;
        const auto payload = file.find("payload")->bytes;
        entries.push_back({std::string(name), {payload.begin(), payload.end()}});
    }
    return entries;
}

std::string load_archive(const std::filesystem::path& archive) {
    std::ifstream stream(archive, std::ios::binary | std::ios::ate);
    const auto size = stream.tellg();
    if (size < static_cast<std::streamoff>(header_size) || size > static_cast<std::streamoff>(max_initfs_archive_size)) {
        throw std::runtime_error("cannot open InitFS or archive size is outside supported bounds");
    }
    std::string storage(static_cast<std::size_t>(size), '\0');
    stream.seekg(0);
    if (!stream.read(storage.data(), static_cast<std::streamsize>(storage.size()))) {
        throw std::runtime_error("could not read InitFS archive");
    }
    if (detail::read_le32(storage) != 0x01ced100) {
        throw std::runtime_error("invalid InitFS header");
    }
    return storage;
}

detail::Field parse_wrapper(std::string_view body) {
    auto wrapper = detail::read_field(body);
    const auto* encrypted = wrapper.find("encrypted");
    if (wrapper.type != FieldType::Object || !body.empty() ||
        !encrypted || encrypted->type != FieldType::Blob) {
        throw std::runtime_error("invalid InitFS encrypted wrapper");
    }
    return wrapper;
}

bool is_plaintext(std::string_view body) {
    return !body.empty() && static_cast<std::uint8_t>(body.front()) == 0x81;
}

core::Result<std::vector<InitFsEntry>> read_archive(const std::filesystem::path& archive,
                                                   const InitFsKey* key,
                                                   const std::filesystem::path& executable) {
    try {
        const auto storage = load_archive(archive);
        const auto body = std::string_view(storage).substr(header_size);
        if (is_plaintext(body)) {
            return parse_entries(body);
        }
        const auto wrapper = parse_wrapper(body);
        return parse_entries(crypt(wrapper.find("encrypted")->bytes,
                                   key ? *key : read_game_key(executable), false));
    } catch (const std::runtime_error& failure) {
        return core::Status::Error(failure.what());
    }
}

void append_size(std::string& output, std::size_t size) {
    while (size >= 128) {
        output.push_back(static_cast<char>((size & 0x7f) | 0x80));
        size >>= 7;
    }
    output.push_back(static_cast<char>(size));
}

// Rebuild the containing fields so their lengths follow the replacement.
// Siblings and their metadata retain their original wire bytes.
std::string replace_blob(const detail::Field& field, const detail::Field& blob, std::string_view payload) {
    if (blob.encoded.data() < field.encoded.data() ||
        blob.encoded.data() >= field.encoded.data() + field.encoded.size()) {
        return std::string(field.encoded);
    }

    const auto prefix_size = field.name.empty() ? 1 : field.name.size() + 2;
    std::string output(field.encoded.substr(0, prefix_size));
    if (&field == &blob) {
        append_size(output, payload.size());
        output.append(payload);
    } else {
        std::string children;
        for (const auto& child : field.children) {
            children.append(replace_blob(child, blob, payload));
        }
        children.push_back('\0');
        append_size(output, children.size());
        output.append(children);
    }
    return output;
}

using Replacements = std::unordered_map<std::string_view, std::string_view>;

std::string replace_file_payloads(std::string_view body, Replacements& replacements) {
    const auto root = parse_file_list(body);
    std::string children;
    for (const auto& item : root.children) {
        const auto& file = *item.find("$file");
        const auto entry = replacements.find(file.find("name")->bytes);
        if (entry == replacements.end()) {
            children.append(item.encoded);
        } else {
            children.append(replace_blob(item, *file.find("payload"), entry->second));
            replacements.erase(entry);
        }
    }
    if (!replacements.empty()) {
        throw std::runtime_error("InitFS entry not found: " + std::string(replacements.begin()->first));
    }
    children.push_back('\0');
    const auto prefix_size = root.name.empty() ? 1 : root.name.size() + 2;
    std::string output(root.encoded.substr(0, prefix_size));
    append_size(output, children.size());
    output.append(children);
    return output;
}

core::Result<std::vector<std::uint8_t>> replace_archive(
    const std::filesystem::path& archive, const InitFsKey* key, const std::filesystem::path& executable,
    std::span<const InitFsReplacement> edits) {
    if (edits.empty()) {
        return core::Status::Error("No InitFS replacements supplied");
    }
    Replacements replacements;
    std::size_t available = max_initfs_archive_size - header_size;
    for (const auto& [name, payload] : edits) {
        if (payload.size() > available) {
            return core::Status::Error("InitFS replacement exceeds the supported archive size");
        }
        available -= payload.size();
        const auto bytes = payload.empty() ? std::string_view{} :
            std::string_view(reinterpret_cast<const char*>(payload.data()), payload.size());
        if (!replacements.emplace(name, bytes).second) {
            return core::Status::Error("Duplicate InitFS replacement: " + std::string(name));
        }
    }
    try {
        const auto storage = load_archive(archive);
        const auto body = std::string_view(storage).substr(header_size);
        std::string updated;
        if (is_plaintext(body)) {
            updated = replace_file_payloads(body, replacements);
        } else {
            const auto wrapper = parse_wrapper(body);
            const auto& encrypted = *wrapper.find("encrypted");
            const auto archive_key = key ? *key : read_game_key(executable);
            const auto plaintext = crypt(encrypted.bytes, archive_key, false);
            const auto edited = replace_file_payloads(plaintext, replacements);
            updated = replace_blob(wrapper, encrypted, crypt(edited, archive_key, true));
        }
        if (updated.size() > max_initfs_archive_size - header_size) {
            return core::Status::Error("edited InitFS exceeds the supported archive size");
        }
        std::vector<std::uint8_t> result(storage.begin(), storage.begin() + header_size);
        result.insert(result.end(), updated.begin(), updated.end());
        return result;
    } catch (const std::runtime_error& failure) {
        return core::Status::Error(failure.what());
    }
}

}  // namespace

core::Result<std::vector<InitFsEntry>> read_initfs(const std::filesystem::path& archive,
                                                 const InitFsKey& key) {
    return read_archive(archive, &key, {});
}

core::Result<std::vector<InitFsEntry>> read_game_initfs(const std::filesystem::path& game_root) {
    return read_archive(game_root / "Data" / "initfs_win32", nullptr, game_root / "Skate.exe");
}

core::Result<std::vector<std::uint8_t>> replace_initfs_entry(
    const std::filesystem::path& archive, const InitFsKey& key, std::string_view name,
    std::span<const std::uint8_t> payload) {
    const InitFsReplacement replacement{name, payload};
    return replace_initfs_entries(archive, key, std::span(&replacement, 1));
}

core::Result<std::vector<std::uint8_t>> replace_game_initfs_entry(
    const std::filesystem::path& game_root, std::string_view name,
    std::span<const std::uint8_t> payload) {
    const InitFsReplacement replacement{name, payload};
    return replace_game_initfs_entries(game_root, std::span(&replacement, 1));
}

core::Result<std::vector<std::uint8_t>> replace_initfs_entries(
    const std::filesystem::path& archive, const InitFsKey& key,
    std::span<const InitFsReplacement> replacements) {
    return replace_archive(archive, &key, {}, replacements);
}

core::Result<std::vector<std::uint8_t>> replace_game_initfs_entries(
    const std::filesystem::path& game_root, std::span<const InitFsReplacement> replacements) {
    return replace_archive(game_root / "Data" / "initfs_win32", nullptr,
                           game_root / "Skate.exe", replacements);
}

}  // namespace reskate::sdk
