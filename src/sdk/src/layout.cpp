#include "reskate/sdk/sdk.hpp"

#include <fstream>
#include <stdexcept>
#include <string_view>

#ifdef _WIN32
#include <Windows.h>
#endif

namespace reskate::sdk {
namespace {

enum class FieldType : std::uint8_t {
    List = 1,
    Object = 2,
    Bool = 6,
    String = 7,
    Int32 = 8,
    Int64 = 9,
    Float = 10,
    Double = 11,
    Guid = 15,
    Sha1 = 16,
    Blob = 19,
};

struct Field {
    FieldType type;
    std::string_view name;
    std::string_view bytes;
    std::vector<Field> children;

    const Field* find(std::string_view key) const {
        const auto it = std::ranges::find(children, key, &Field::name);
        return it == children.end() ? nullptr : &*it;
    }
};

std::uint32_t read_le32(std::string_view bytes) {
    std::uint32_t value = 0;
    for (unsigned i = 0; i < 4; ++i) {
        value |= static_cast<std::uint32_t>(static_cast<std::uint8_t>(bytes[i])) << (i * 8);
    }
    return value;
}

Field read_field(std::string_view& remaining, unsigned depth = 0) {
    const auto take = [&remaining](std::size_t size) {
        if (size > remaining.size()) {
            throw std::runtime_error("truncated DbObject field");
        }
        const auto data = remaining.substr(0, size);
        remaining.remove_prefix(size);
        return data;
    };
    const auto read_size = [&take] {
        std::uint32_t result = 0;
        for (unsigned shift = 0; shift < 32; shift += 7) {
            const auto byte = static_cast<std::uint8_t>(take(1).front());
            if (shift == 28 && byte > 0x0f) {
                throw std::runtime_error("invalid DbObject size");
            }
            result |= static_cast<std::uint32_t>(byte & 0x7f) << shift;
            if ((byte & 0x80) == 0) {
                return result;
            }
        }
        throw std::runtime_error("invalid DbObject size");
    };

    if (depth > 64) {
        throw std::runtime_error("DbObject nesting exceeds 64 levels");
    }
    const auto tag = static_cast<std::uint8_t>(take(1).front());
    Field field{static_cast<FieldType>(tag & 0x7f), {}, {}, {}};
    if ((tag & 0x80) == 0) {
        const auto end = remaining.find('\0');
        if (end == std::string_view::npos || end == 0) {
            throw std::runtime_error("unterminated DbObject field name");
        }
        field.name = take(end + 1).substr(0, end);
    }
    switch (field.type) {
    case FieldType::List:
    case FieldType::Object: {
        auto children = take(read_size());
        if (children.empty() || children.back() != '\0') {
            throw std::runtime_error("missing DbObject container terminator");
        }
        children.remove_suffix(1);
        while (!children.empty()) {
            field.children.push_back(read_field(children, depth + 1));
        }
        break;
    }
    case FieldType::String:
        field.bytes = take(read_size());
        if (field.bytes.empty() || field.bytes.find('\0') != field.bytes.size() - 1) {
            throw std::runtime_error("invalid DbObject string");
        }
        field.bytes.remove_suffix(1);
        break;
    case FieldType::Blob: field.bytes = take(read_size()); break;
    case FieldType::Bool: field.bytes = take(1); break;
    case FieldType::Int32:
    case FieldType::Float: field.bytes = take(4); break;
    case FieldType::Int64:
    case FieldType::Double: field.bytes = take(8); break;
    case FieldType::Guid: field.bytes = take(16); break;
    case FieldType::Sha1: field.bytes = take(20); break;
    default: throw std::runtime_error("unsupported DbObject field tag " + std::to_string(tag));
    }
    return field;
}

LayoutManifest parse_manifest(std::string_view bytes) {
    constexpr auto header_size = 0x22c;
    constexpr auto layout_magic = 0x01ced100;
    if (bytes.size() < header_size || read_le32(bytes) != layout_magic) {
        throw std::runtime_error("invalid layout.toc header");
    }
    bytes.remove_prefix(header_size);
    const auto root = read_field(bytes);
    if (root.type != FieldType::Object || !bytes.empty()) {
        throw std::runtime_error("invalid layout.toc root object");
    }

    LayoutManifest result;
    const auto* bundles = root.find("superBundles");
    if (!bundles || bundles->type != FieldType::List) {
        throw std::runtime_error("missing or invalid superBundles list");
    }
    for (const auto& bundle : bundles->children) {
        const auto* name = bundle.find("name");
        if (bundle.type != FieldType::Object || !name ||
            name->type != FieldType::String || name->bytes.empty()) {
            throw std::runtime_error("invalid superbundle name");
        }
        result.superbundles.emplace_back(name->bytes);
    }
    if (const auto* head = root.find("head")) {
        if (head->type != FieldType::Int32) {
            throw std::runtime_error("invalid layout head");
        }
        result.head = read_le32(head->bytes);
    }
    // Studio selects the locator width from the archive tables, independently of persistentIndex.
    for (const auto name : {"layeredInstallChunkFiles", "unlayeredInstallChunkFiles"}) {
        if (const auto* files = root.find(name)) {
            if (files->type != FieldType::Blob) {
                throw std::runtime_error("invalid install chunk file table");
            }
            result.layout_kind = BuildLayoutKind::PersistentCatalog;
        }
    }
    if (result.layout_kind == BuildLayoutKind::AutoDetect) {
        const auto* manifest = root.find("installManifest");
        const auto* chunks = manifest && manifest->type == FieldType::Object ?
            manifest->find("installChunks") : nullptr;
        if (chunks && chunks->type == FieldType::List && !chunks->children.empty()) {
            result.layout_kind = BuildLayoutKind::LegacyCompactCatalog;
        }
    }
    const auto* install = root.find("installManifest");
    const auto* chunks = install ? install->find("installChunks") : nullptr;
    if (chunks) {
        for (std::size_t index = 0; index < chunks->children.size(); ++index) {
            const auto& chunk = chunks->children[index];
            const auto* directory = chunk.find("installBundle");
            const auto* persistent = chunk.find("persistentIndex");
            if (!directory || directory->type != FieldType::String || directory->bytes.empty()) {
                continue;
            }
            const auto path = std::filesystem::path(
                std::u8string(directory->bytes.begin(), directory->bytes.end()));
            if (path.has_root_path() || directory->bytes.find_first_of(":\\") != std::string_view::npos ||
                std::ranges::any_of(path, [](const auto& part) { return part == "." || part == ".."; })) {
                throw std::runtime_error("invalid install catalog directory");
            }
            const bool use_persistent = result.layout_kind == BuildLayoutKind::PersistentCatalog;
            if (use_persistent && (!persistent || persistent->type != FieldType::Int32)) {
                continue;
            }
            const auto id = use_persistent ? read_le32(persistent->bytes) : static_cast<std::uint32_t>(index);
            result.catalogs.push_back({id, path});
        }
    }
    return result;
}

core::Result<LayoutManifest> read_manifest(const std::filesystem::path& file,
                                           std::string_view label) {
    constexpr std::streamoff max_layout_size = 16 * 1024 * 1024;
    std::ifstream stream(file, std::ios::binary | std::ios::ate);
    const auto size = stream.tellg();
    const auto error = [label](std::string_view message) {
        return core::Status::Error(std::string(label) + ": " + std::string(message));
    };
    if (size < 0 || size > max_layout_size) {
        return error("cannot open layout or layout size exceeds 16 MiB");
    }
    std::string bytes(static_cast<std::size_t>(size), '\0');
    stream.seekg(0);
    if (!stream.read(bytes.data(), static_cast<std::streamsize>(bytes.size()))) {
        return error("could not read layout");
    }
    try {
        return parse_manifest(bytes);
    } catch (const std::runtime_error& failure) {
        return error(failure.what());
    }
}

bool is_link(const std::filesystem::path& path, std::filesystem::file_status status) {
    if (std::filesystem::is_symlink(status)) {
        return true;
    }
#ifdef _WIN32
    const auto attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT);
#else
    (void)path;
    return false;
#endif
}

}  // namespace

core::Result<GameLayout> read_game_layout(const std::filesystem::path& game_root, bool include_patch) {
    if (game_root.empty()) {
        return core::Status::Error("game root is empty");
    }
    auto base = read_manifest(game_root / "Data" / "layout.toc", "Data/layout.toc");
    if (!base) {
        return base.status();
    }
    GameLayout result{std::move(base).value(), std::nullopt};
    if (!include_patch) {
        return result;
    }

    const auto patch = game_root / "Patch";
    std::error_code ec;
    const auto patch_status = std::filesystem::symlink_status(patch, ec);
    if (patch_status.type() == std::filesystem::file_type::not_found) {
        return result;
    }
    if (ec || is_link(patch, patch_status) || !std::filesystem::is_directory(patch_status)) {
        return core::Status::Error("Patch must be an accessible directory without a link or reparse point");
    }
    const auto patch_file = patch / "layout.toc";
    const auto file_status = std::filesystem::symlink_status(patch_file, ec);
    if (file_status.type() == std::filesystem::file_type::not_found) {
        return result;
    }
    if (ec || is_link(patch_file, file_status) || !std::filesystem::is_regular_file(file_status)) {
        return core::Status::Error("Patch/layout.toc must be an accessible regular file without a link");
    }
    auto patch_manifest = read_manifest(patch_file, "Patch/layout.toc");
    if (!patch_manifest) {
        return patch_manifest.status();
    }
    result.patch = std::move(patch_manifest).value();
    return result;
}

}  // namespace reskate::sdk
