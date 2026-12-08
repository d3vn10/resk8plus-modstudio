#include "reskate/sdk/asset_cache.hpp"

#include <windows.h>

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <set>

namespace reskate::sdk {
namespace {

namespace fs = std::filesystem;

// Bump when the resolver or EBX parser changes what gets stored in an index.
constexpr std::uint32_t format_version = 1;
constexpr std::uint32_t max_records = 10'000'000;
constexpr std::uint32_t max_string = 1u << 20;
constexpr std::uint32_t max_stamp = 16u << 20;
#ifdef RESKATE_ENABLE_CAS_CODECS
constexpr std::uint32_t codec_profile = 1;
#else
constexpr std::uint32_t codec_profile = 0;
#endif

struct FileHandle {
    HANDLE value;
    ~FileHandle() {
        if (value != INVALID_HANDLE_VALUE) {
            CloseHandle(value);
        }
    }
    explicit operator bool() const { return value != INVALID_HANDLE_VALUE; }
};

fs::path cache_directory() {
    wchar_t* value = nullptr;
    const auto status = _wdupenv_s(&value, nullptr, L"LOCALAPPDATA");
    const std::unique_ptr<wchar_t, decltype(&std::free)> directory(value, &std::free);
    if (status || !value || !*value || !fs::path(value).is_absolute()) {
        return {};
    }
    return fs::path(value) / L"ReSkateModStudio" / L"AssetCache";
}

bool is_build_hash(std::string_view hash) {
    return hash.size() == 64 && hash.find_first_not_of("0123456789abcdef") == hash.npos;
}

std::string utf8_path(const fs::path& path) {
    const auto text = path.generic_u8string();
    return {text.begin(), text.end()};
}

template <typename T>
void append_value(std::string& dest, const T& value) {
    dest.append(reinterpret_cast<const char*>(&value), sizeof(value));
}

// Changes to a file's data or metadata update NTFS ChangeTime. File identity also
// catches atomic replacements, even when the replacement preserves LastWriteTime.
bool append_file_stamp(std::string& stamp, const fs::path& root, const fs::path& path) {
    const FileHandle file{CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT, nullptr)};
    FILE_BASIC_INFO basic{};
    FILE_STANDARD_INFO size{};
    FILE_ID_INFO id{};
    wchar_t filesystem[16]{};
    if (!file ||
        !GetVolumeInformationByHandleW(file.value, nullptr, 0, nullptr, nullptr, nullptr,
                                      filesystem, static_cast<DWORD>(std::size(filesystem))) ||
        std::wstring_view(filesystem) != L"NTFS" ||
        !GetFileInformationByHandleEx(file.value, FileBasicInfo, &basic, sizeof(basic)) ||
        !GetFileInformationByHandleEx(file.value, FileStandardInfo, &size, sizeof(size)) ||
        !GetFileInformationByHandleEx(file.value, FileIdInfo, &id, sizeof(id)) ||
        basic.ChangeTime.QuadPart == 0 ||
        (basic.FileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY))) {
        return false;
    }
    stamp += utf8_path(path.lexically_relative(root));
    stamp += '\0';
    append_value(stamp, size.EndOfFile.QuadPart);
    append_value(stamp, basic.LastWriteTime.QuadPart);
    append_value(stamp, basic.ChangeTime.QuadPart);
    append_value(stamp, id.VolumeSerialNumber);
    append_value(stamp, id.FileId.Identifier);
    return stamp.size() <= max_stamp;
}

std::optional<std::string> installation_stamp(
    const fs::path& root, bool include_patch, std::stop_token stop) {
    std::vector<fs::path> files;
    for (const auto* name : {L"Data", L"Patch"}) {
        const bool patch = std::wstring_view(name) == L"Patch";
        if (patch && !include_patch) {
            continue;
        }
        const auto layer = root / name;
        const auto attributes = GetFileAttributesW(layer.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES && patch &&
            GetLastError() == ERROR_FILE_NOT_FOUND) {
            continue;
        }
        if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY) ||
            (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
            return std::nullopt;
        }
        for (const auto& entry : fs::recursive_directory_iterator(layer)) {
            const auto path = entry.path();
            const auto flags = GetFileAttributesW(path.c_str());
            if (stop.stop_requested() || flags == INVALID_FILE_ATTRIBUTES ||
                (flags & FILE_ATTRIBUTE_REPARSE_POINT)) {
                return std::nullopt;
            }
            const auto extension = path.extension().native();
            if (_wcsicmp(extension.c_str(), L".toc") == 0 ||
                 _wcsicmp(extension.c_str(), L".sb") == 0 ||
                 _wcsicmp(extension.c_str(), L".cas") == 0) {
                files.push_back(path);
            }
        }
    }
    std::ranges::sort(files);
    auto stamp = utf8_path(root);
    stamp += '\0';
    for (const auto& path : files) {
        if (stop.stop_requested() || !append_file_stamp(stamp, root, path)) {
            return std::nullopt;
        }
    }
    return stamp;
}

template <typename T>
bool read_value(std::istream& stream, T& value) {
    return static_cast<bool>(stream.read(reinterpret_cast<char*>(&value), sizeof(value)));
}

template <typename T>
void write_value(std::ostream& stream, const T& value) {
    stream.write(reinterpret_cast<const char*>(&value), sizeof(value));
}

bool read_string(std::istream& stream, std::string& value, std::uint32_t limit) {
    std::uint32_t size;
    if (!read_value(stream, size) || size > limit) {
        return false;
    }
    value.resize(size);
    return static_cast<bool>(stream.read(value.data(), size));
}

void write_string(std::ostream& stream, std::string_view value) {
    write_value(stream, static_cast<std::uint32_t>(value.size()));
    stream.write(value.data(), value.size());
}

bool read_header(std::istream& stream, AssetIndexDetail& detail) {
    std::uint32_t version, codecs;
    std::uint8_t mode;
    if (!read_value(stream, version) || version != format_version ||
        !read_value(stream, codecs) || codecs != codec_profile ||
        !read_value(stream, mode) || mode > 1) {
        return false;
    }
    detail = mode == 1 ? AssetIndexDetail::EbxTypes : AssetIndexDetail::MetadataOnly;
    return true;
}

fs::path snapshot_path(const fs::path& directory, const fs::path& root,
                       std::string_view hash, bool patch) {
    if (patch && GetFileAttributesW((root / L"Patch").c_str()) == INVALID_FILE_ATTRIBUTES &&
        GetLastError() == ERROR_FILE_NOT_FOUND) {
        patch = false;
    }
    // The full canonical path is also checked in the stamp.
    return directory / (std::string(hash) + "-" + std::to_string(fs::hash_value(root)) +
                        (patch ? "-patch-" : "-base-") + std::to_string(codec_profile) + ".idx");
}

std::optional<AssetIndex> read_snapshot(const fs::path& path, const std::string& stamp,
                                        AssetIndexDetail& detail, std::stop_token stop) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    const auto file_size = file.tellg();
    file.seekg(0);
    AssetIndex index;
    std::string stored_stamp;
    std::uint32_t count;
    if (!read_header(file, detail) || !read_string(file, stored_stamp, max_stamp) ||
        stored_stamp != stamp || !read_value(file, index.superbundle_count) ||
        !read_value(file, index.bundle_count) || !read_value(file, count) ||
        count > max_records || count > (file_size - file.tellg()) / 13) {
        return std::nullopt;
    }
    index.records.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        IndexedAsset record{};
        std::uint8_t kind;
        if (stop.stop_requested() || !read_value(file, kind) || kind > 2 ||
            !read_value(file, record.encoded_size) || !read_string(file, record.name, max_string) ||
            !read_string(file, record.type, max_string)) {
            return std::nullopt;
        }
        record.kind = static_cast<AssetKind>(kind);
        index.records.push_back(std::move(record));
    }
    return file.peek() == std::char_traits<char>::eof() && !file.bad()
        ? std::optional<AssetIndex>(std::move(index)) : std::nullopt;
}

void write_snapshot(const fs::path& path, const std::string& stamp, const AssetIndex& index,
                    AssetIndexDetail detail, std::stop_token stop) {
    if (index.records.size() > max_records) {
        return;
    }
    auto temporary = path;
    temporary.replace_extension(L".tmp");
    std::error_code error;
    fs::remove(temporary, error);
    if (error) {
        return;
    }
    std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
    write_value(file, format_version);
    write_value(file, codec_profile);
    write_value(file, static_cast<std::uint8_t>(detail == AssetIndexDetail::EbxTypes));
    write_string(file, stamp);
    write_value(file, index.superbundle_count);
    write_value(file, index.bundle_count);
    write_value(file, static_cast<std::uint32_t>(index.records.size()));
    for (const auto& record : index.records) {
        if (!file || stop.stop_requested() || record.name.size() > max_string ||
            record.type.size() > max_string) {
            file.setstate(std::ios::failbit);
            break;
        }
        write_value(file, static_cast<std::uint8_t>(record.kind));
        write_value(file, record.encoded_size);
        write_string(file, record.name);
        write_string(file, detail == AssetIndexDetail::EbxTypes ? std::string_view(record.type) : "");
    }
    file.close();
    if (file && !stop.stop_requested()) {
        MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    }
    fs::remove(temporary, error);
}

FileHandle lock_cache(const fs::path& directory) {
    return {CreateFileW((directory / L"cache.lock").c_str(), GENERIC_WRITE, 0, nullptr,
                        OPEN_ALWAYS, FILE_FLAG_OPEN_REPARSE_POINT, nullptr)};
}

core::Result<AssetIndex> scan(const fs::path& root, bool patch, AssetIndexDetail detail,
                              std::stop_token stop) {
    if (stop.stop_requested()) {
        return core::Status::Error("asset indexing cancelled");
    }
    FrostbiteAssetManager manager;
    const auto status = manager.load(root, patch);
    return status ? manager.index_assets(stop, detail) : core::Result<AssetIndex>(status);
}

bool is_snapshot(const fs::path& path) {
    const auto name = utf8_path(path.filename());
    return name.size() > 65 && name[64] == '-' && is_build_hash(std::string_view(name).substr(0, 64)) &&
           (path.extension() == L".idx" || path.extension() == L".tmp");
}

struct MatchingSnapshot {
    fs::path path;
    AssetIndex index;
};

std::optional<MatchingSnapshot> find_matching_build(
    const fs::path& target, const std::string& stamp, AssetIndexDetail detail, std::stop_token stop) {
    const auto suffix = target.filename().native().substr(64);
    for (const auto& entry : fs::directory_iterator(target.parent_path())) {
        if (stop.stop_requested()) {
            break;
        }
        const auto& path = entry.path();
        const auto name = path.filename().native();
        if (path == target || !is_snapshot(path) || name.substr(64) != suffix ||
            !fs::is_regular_file(entry.symlink_status())) {
            continue;
        }
        AssetIndexDetail stored_detail;
        auto index = read_snapshot(path, stamp, stored_detail, stop);
        if (index && (detail == AssetIndexDetail::MetadataOnly || stored_detail == detail)) {
            return MatchingSnapshot{path, std::move(*index)};
        }
    }
    return std::nullopt;
}

}  // namespace

std::optional<AssetIndexDetail> cached_asset_detail(const fs::path& root, bool include_patch) {
    try {
        const auto directory = cache_directory();
        const auto canonical = fs::canonical(root);
        const auto hash = executable_fingerprint(canonical);
        if (!directory.empty() && hash) {
            const auto path = snapshot_path(directory, canonical, *hash, include_patch);
            if (fs::exists(path)) {
                const auto stamp = installation_stamp(canonical, include_patch, {});
                AssetIndexDetail detail;
                if (stamp && read_snapshot(path, *stamp, detail, {})) {
                    return detail;
                }
            }
        }
    } catch (const fs::filesystem_error&) {
    }
    return std::nullopt;
}

core::Result<AssetIndex> load_asset_index(const fs::path& root, bool include_patch,
                                         AssetIndexDetail detail, std::stop_token stop) {
    fs::path canonical, path;
    std::optional<std::string> stamp, hash;
    const auto directory = cache_directory();
    try {
        if (!directory.empty() && !stop.stop_requested()) {
            canonical = fs::canonical(root);
            hash = executable_fingerprint(canonical);
            if (hash) {
                fs::create_directories(directory);
                stamp = installation_stamp(canonical, include_patch, stop);
                path = snapshot_path(directory, canonical, *hash, include_patch);
            }
        }
    } catch (const fs::filesystem_error&) {
        stamp.reset();
    }
    if (!stamp) {
        return scan(root, include_patch, detail, stop);
    }

    // Hold the same lock as Clear through publication. A concurrent caller may
    // scan independently if the cache is busy, but cannot repopulate it after Clear.
    const auto lock = lock_cache(directory);
    if (!lock) {
        return scan(root, include_patch, detail, stop);
    }
    AssetIndexDetail stored_detail;
    auto cached = read_snapshot(path, *stamp, stored_detail, stop);
    if (cached && detail == AssetIndexDetail::EbxTypes && stored_detail != detail) {
        cached.reset();
    }
    fs::path shared_snapshot;
    if (!cached) {
        try {
            if (auto match = find_matching_build(path, *stamp, detail, stop)) {
                cached = std::move(match->index);
                shared_snapshot = std::move(match->path);
            }
        } catch (const fs::filesystem_error&) {
            // The current build can still be scanned.
        }
    }
    if (cached) {
        try {
            if (installation_stamp(canonical, include_patch, stop) != stamp) {
                return scan(root, include_patch, detail, stop);
            }
        } catch (const fs::filesystem_error&) {
            return scan(root, include_patch, detail, stop);
        }
        if (!shared_snapshot.empty() && !stop.stop_requested()) {
            // The executable does not affect index contents. Record the new build
            // without duplicating this immutable snapshot when hard links are available.
            auto temporary = path;
            temporary.replace_extension(L".tmp");
            std::error_code error;
            fs::remove(temporary, error);
            if (!error && CreateHardLinkW(temporary.c_str(), shared_snapshot.c_str(), nullptr)) {
                MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
                fs::remove(temporary, error);
            } else {
                write_snapshot(path, *stamp, *cached, detail, stop);
            }
        }
        if (detail == AssetIndexDetail::MetadataOnly) {
            for (auto& record : cached->records) {
                record.type.clear();
            }
        }
        if (stop.stop_requested()) {
            return core::Status::Error("asset indexing cancelled");
        }
        return std::move(*cached);
    }

    auto result = scan(canonical, include_patch, detail, stop);
    if (result && !stop.stop_requested()) {
        try {
            if (installation_stamp(canonical, include_patch, stop) == stamp &&
                executable_fingerprint(canonical) == hash) {
                // Keep unknown types from unsupported payloads, but retry transient archive reads.
                write_snapshot(path, *stamp, result.value(),
                    result.value().ebx_type_reads_complete ? detail : AssetIndexDetail::MetadataOnly,
                    stop);
            }
        } catch (const fs::filesystem_error&) {
            // Cache availability must not prevent browsing the installation.
        }
    }
    return result;
}

core::Result<std::vector<std::string>> cached_game_builds() {
    try {
        const auto directory = cache_directory();
        std::set<std::string> hashes;
        if (!directory.empty() && fs::exists(directory)) {
            for (const auto& entry : fs::directory_iterator(directory)) {
                const auto& path = entry.path();
                if (is_snapshot(path) && path.extension() == L".idx" && entry.is_regular_file()) {
                    std::ifstream file(path, std::ios::binary);
                    // List either codec profile, irrespective of the running executable.
                    std::uint32_t version;
                    if (read_value(file, version) && version == format_version) {
                        hashes.insert(utf8_path(path.filename()).substr(0, 64));
                    }
                }
            }
        }
        return std::vector<std::string>(hashes.begin(), hashes.end());
    } catch (const fs::filesystem_error&) {
        return core::Status::Error("Could not list the asset cache.");
    }
}

core::Status clear_asset_cache() {
    try {
        const auto directory = cache_directory();
        if (directory.empty()) {
            return core::Status::Error("Could not locate the asset cache.");
        }
        if (!fs::exists(directory)) {
            return core::Status::Ok();
        }
        const auto lock = lock_cache(directory);
        if (!lock) {
            return core::Status::Error("Could not lock the asset cache. Try again after indexing finishes.");
        }
        std::vector<fs::path> snapshots;
        for (const auto& entry : fs::directory_iterator(directory)) {
            if (is_snapshot(entry.path()) && fs::is_regular_file(entry.symlink_status())) {
                snapshots.push_back(entry.path());
            }
        }
        for (const auto& path : snapshots) {
            fs::remove(path);
        }
        return core::Status::Ok();
    } catch (const fs::filesystem_error&) {
        return core::Status::Error("Could not clear all asset cache entries.");
    }
}

}  // namespace reskate::sdk
