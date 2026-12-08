#include "reskate/sdk/sdk.hpp"

#include "reskate/sdk/ebx.hpp"

#include <windows.h>

#ifdef RESKATE_ENABLE_CAS_CODECS
#include <lz4.h>
#include <zlib.h>
#include <zstd.h>
#endif

#include <algorithm>
#include <charconv>
#include <fstream>
#include <map>
#include <set>
#include <span>
#include <stdexcept>

namespace reskate::sdk {
namespace {

constexpr std::size_t toc_envelope_size = 0x22c;
constexpr std::size_t max_bundle_size = 64 * 1024 * 1024;
constexpr std::size_t max_asset_size = 512 * 1024 * 1024;

std::string_view slice(std::string_view bytes, std::size_t offset, std::size_t size) {
    if (offset > bytes.size() || size > bytes.size() - offset) {
        throw std::runtime_error("truncated archive structure");
    }
    return bytes.substr(offset, size);
}

std::uint64_t number(std::string_view bytes, std::size_t offset, std::size_t width, bool little = false) {
    const auto field = slice(bytes, offset, width);
    std::uint64_t result = 0;
    for (std::size_t i = 0; i < width; ++i) {
        const auto position = little ? width - i - 1 : i;
        result = (result << 8) | static_cast<unsigned char>(field[position]);
    }
    return result;
}

std::string normalized_name(std::string_view name) {
    std::string result(name);
    for (auto& c : result) {
        if (c >= 'A' && c <= 'Z') {
            c += 'a' - 'A';
        } else if (c == '\\') {
            c = '/';
        }
    }
    return result;
}

constexpr std::array<std::size_t, 16> guid_positions{
    6, 4, 2, 0, 11, 9, 16, 14, 19, 21, 24, 26, 28, 30, 32, 34};

io::Guid parse_guid(std::string_view name) {
    if (name.size() != 36 || name[8] != '-' || name[13] != '-' ||
        name[18] != '-' || name[23] != '-') {
        throw std::runtime_error("chunk name must be a GUID");
    }
    io::Guid guid;
    for (std::size_t i = 0; i < guid_positions.size(); ++i) {
        const auto begin = name.data() + guid_positions[i];
        const auto [end, error] = std::from_chars(begin, begin + 2, guid.bytes[i], 16);
        if (error != std::errc{} || end != begin + 2) {
            throw std::runtime_error("chunk name must be a GUID");
        }
    }
    return guid;
}

std::string format_guid(std::span<const std::uint8_t, 16> bytes) {
    constexpr std::string_view hex = "0123456789abcdef";
    std::string name(36, '-');
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        name[guid_positions[i]] = hex[bytes[i] >> 4];
        name[guid_positions[i] + 1] = hex[bytes[i] & 0xf];
    }
    return name;
}

struct ArchiveReadError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

class ArchiveReader {
public:
    explicit ArchiveReader(const std::filesystem::path& root, const GameLayout& layout)
        : root_(root), layout_(layout) {}

    std::string read(const std::filesystem::path& path, std::uint64_t offset, std::size_t size) {
        auto [it, inserted] = files_.try_emplace(path);
        auto& file = it->second;
        if (inserted) {
            file.stream.open(path, std::ios::binary | std::ios::ate);
            const auto end = file.stream.tellg();
            if (end < 0) {
                files_.erase(it);
                throw ArchiveReadError("cannot open archive " + path.string());
            }
            file.size = static_cast<std::uint64_t>(end);
        }
        if (offset > file.size || size > file.size - offset) {
            throw std::runtime_error("range exceeds archive " + path.string());
        }
        std::string bytes(size, '\0');
        file.stream.clear();
        file.stream.seekg(static_cast<std::streamoff>(offset));
        if (!file.stream.read(bytes.data(), static_cast<std::streamsize>(size))) {
            throw ArchiveReadError("could not read archive " + path.string());
        }
        return bytes;
    }

    std::string read_cas(TocChunkLocation location, std::size_t max_size) {
        if (location.size > max_size) {
            throw std::runtime_error("CAS range exceeds extraction size limit");
        }
        const bool persistent = layout_.layout_kind() != BuildLayoutKind::LegacyCompactCatalog;
        const bool patch = (location.cas_id >> (persistent ? 48 : 16) & 0xff) != 0;
        const auto id = static_cast<std::uint32_t>(
            persistent ? (location.cas_id >> 16) & 0xffffffff : (location.cas_id >> 8) & 0xff);
        const auto index = location.cas_id & 0xff;
        const auto find_catalog = [id](const LayoutManifest& manifest) {
            return std::ranges::find(manifest.catalogs, id, &LayoutManifest::Catalog::id);
        };
        const auto& manifest = patch && layout_.patch ? *layout_.patch : layout_.base;
        const auto found = find_catalog(manifest);
        const auto base = find_catalog(layout_.base);
        if (found == manifest.catalogs.end() && base == layout_.base.catalogs.end()) {
            throw std::runtime_error("unknown CAS catalog " + std::to_string(id));
        }
        const auto& directory = found != manifest.catalogs.end() ? found->directory : base->directory;
        const auto filename = (index < 10 ? "cas_0" : "cas_") + std::to_string(index) + ".cas";
        return read(root_ / (patch ? "Patch" : "Data") / directory / filename,
                    location.offset, location.size);
    }

    std::vector<char> decode(std::string_view encoded, std::optional<std::uint32_t> expected) {
        if (expected && *expected > max_asset_size) {
            throw std::runtime_error("asset exceeds decoded size limit");
        }
        std::vector<char> result;
        if (expected) {
            result.reserve(*expected);
        }
        while (!encoded.empty()) {
            const auto size_word = number(encoded, 0, 4);
            const auto decoded_size = size_word & 0xffffff;
            const auto codec = number(encoded, 4, 1) & 0x7f;
            const auto flags = number(encoded, 5, 1);
            const auto encoded_size = codec == 0 ? decoded_size :
                ((flags & 0xf) << 16) | number(encoded, 6, 2);
            const auto block = slice(encoded, 8, encoded_size);
            const auto limit = expected ? *expected : max_asset_size;
            if (decoded_size == 0 || decoded_size > limit - result.size()) {
                throw std::runtime_error("invalid CAS decoded size");
            }
            const auto start = result.size();
            result.resize(start + decoded_size);
            switch (codec) {
            case 0:
                std::ranges::copy(block, result.begin() + start);
                break;
            case 0x02:
            case 0x09:
            case 0x0f:
                if (codec == 0x0f && (size_word >> 24) != 0) {
                    throw std::runtime_error("Zstandard CAS block requires a game dictionary");
                }
#ifdef RESKATE_ENABLE_CAS_CODECS
                decode_compressed(codec, block, std::span(result.data() + start, decoded_size));
                break;
#else
                throw std::runtime_error("CAS codec " + std::to_string(codec) +
                                         " requires a build with RESKATE_ENABLE_CAS_CODECS");
#endif
            case 0x11:
            case 0x15:
                if (decompress_oodle(block, result.data() + start, decoded_size) !=
                    static_cast<std::ptrdiff_t>(decoded_size)) {
                    throw std::runtime_error("Oodle CAS decompression failed");
                }
                break;
            default:
                throw std::runtime_error("unsupported CAS codec " + std::to_string(codec));
            }
            encoded.remove_prefix(8 + encoded_size);
        }
        if (expected && result.size() != *expected) {
            throw std::runtime_error("CAS payload size differs from bundle metadata");
        }
        return result;
    }

    ~ArchiveReader() {
        if (oodle_module_) {
            FreeLibrary(oodle_module_);
        }
    }

private:
#ifdef RESKATE_ENABLE_CAS_CODECS
    static void decode_compressed(std::uint64_t codec, std::string_view block,
                                  std::span<char> output) {
        if (codec == 0x02) {
            auto written = static_cast<uLongf>(output.size());
            auto consumed = static_cast<uLong>(block.size());
            if (uncompress2(reinterpret_cast<Bytef*>(output.data()), &written,
                            reinterpret_cast<const Bytef*>(block.data()), &consumed) != Z_OK ||
                written != output.size() || consumed != block.size()) {
                throw std::runtime_error("zlib CAS decompression failed");
            }
        } else if (codec == 0x09) {
            if (LZ4_decompress_safe(block.data(), output.data(), static_cast<int>(block.size()),
                                    static_cast<int>(output.size())) != static_cast<int>(output.size())) {
                throw std::runtime_error("LZ4 CAS decompression failed");
            }
        } else {
            const auto written = ZSTD_decompress(output.data(), output.size(), block.data(), block.size());
            if (ZSTD_isError(written) || written != output.size()) {
                throw std::runtime_error("Zstandard CAS decompression failed");
            }
        }
    }
#endif

    using OodleDecompress = std::ptrdiff_t (*)(const void*, std::ptrdiff_t, void*, std::ptrdiff_t,
        int, int, int, void*, std::ptrdiff_t, void*, void*, void*, std::ptrdiff_t, int);

    std::ptrdiff_t decompress_oodle(std::string_view source, char* destination,
                                   std::ptrdiff_t destination_size) {
        if (!oodle_module_) {
            const auto path = std::filesystem::absolute(root_ / "oo2core_9_win64.dll");
            oodle_module_ = LoadLibraryExW(path.c_str(), nullptr,
                LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
        }
        if (!oodle_module_) {
            throw std::runtime_error("could not load oo2core_9_win64.dll from the game root");
        }
        const auto decompress = reinterpret_cast<OodleDecompress>(
            GetProcAddress(oodle_module_, "OodleLZ_Decompress"));
        if (!decompress) {
            throw std::runtime_error("game Oodle DLL has no OodleLZ_Decompress export");
        }
        constexpr int fuzz_safe = 1;
        constexpr int all_phases = 3;
        return decompress(source.data(), source.size(), destination, destination_size,
                          fuzz_safe, 0, 0, nullptr, 0, nullptr, nullptr, nullptr, 0, all_phases);
    }

    struct OpenFile {
        std::ifstream stream;
        std::uint64_t size = 0;
    };

    const std::filesystem::path& root_;
    const GameLayout& layout_;
    std::map<std::filesystem::path, OpenFile> files_;
    HMODULE oodle_module_ = nullptr;
};

std::vector<TocChunkLocation> bundle_locations(std::string_view region, bool compact) {
    const auto flags_offset = number(region, 8, 4);
    const auto count = number(region, 12, 4);
    const auto table_offset = number(region, 16, 4);
    if (table_offset < 36 || table_offset > flags_offset) {
        throw std::runtime_error("invalid bundle location table");
    }
    const auto flags = slice(region, flags_offset, count);
    auto locations = slice(region, table_offset, flags_offset - table_offset);
    std::vector<TocChunkLocation> result;
    std::uint64_t id = 0;
    for (const auto flag : flags) {
        if (flag != 0) {
            const auto width = compact ? 4 : 8;
            id = number(locations, 0, width);
            locations.remove_prefix(width);
        } else if (result.empty()) {
            throw std::runtime_error("bundle starts without a CAS identifier");
        }
        result.push_back({id, static_cast<std::uint32_t>(number(locations, 0, 4)),
                          static_cast<std::uint32_t>(number(locations, 4, 4))});
        locations.remove_prefix(8);
    }
    return result;
}

struct Match {
    std::size_t index;
    std::optional<std::uint32_t> size;
    std::uint32_t resource_type = 0;
    std::uint64_t rid = 0;
};

template <typename Visitor>
bool visit_metadata(std::string_view metadata, std::size_t location_count, AssetKind kind,
                    Visitor visit) {
    if (number(metadata, 0, 4) != metadata.size() - 4 || number(metadata, 4, 4) != 0xd68e799d) {
        throw std::runtime_error("unsupported binary bundle metadata header");
    }
    const auto total = number(metadata, 8, 4, true);
    const auto ebx = number(metadata, 12, 4, true);
    const auto res = number(metadata, 16, 4, true);
    const auto chunks = number(metadata, 20, 4, true);
    const auto strings_offset = number(metadata, 24, 4, true) + 4;
    if (total != ebx + res + chunks || total + 1 != location_count ||
        strings_offset > metadata.size()) {
        throw std::runtime_error("invalid binary bundle asset counts or string table");
    }
    const auto records = slice(metadata, 36 + total * 20, (ebx + res) * 8);
    const auto resource_offset = 36 + total * 20 + records.size();
    if (kind == AssetKind::Chunk) {
        const auto table = slice(metadata, resource_offset + res * 28, chunks * 24);
        for (auto i = chunks; i-- > 0;) {
            const auto entry = table.substr(i * 24, 16);
            if (visit(entry, Match{1 + ebx + res + i, std::nullopt})) {
                return true;
            }
        }
        return false;
    }
    const auto strings = metadata.substr(strings_offset);
    const auto first = kind == AssetKind::Ebx ? 0 : ebx;
    const auto end = kind == AssetKind::Ebx ? ebx : ebx + res;
    bool matched = false;
    for (auto i = end; i-- > first;) {
        const auto offset = number(records, i * 8, 4, true);
        if (offset >= strings.size()) {
            throw std::runtime_error("binary bundle asset name offset exceeds string table");
        }
        const auto string_end = strings.find('\0', offset);
        if (string_end == std::string_view::npos) {
            throw std::runtime_error("unterminated binary bundle asset name");
        }
        // Check the remaining name offsets in this bundle before accepting a named match.
        if (!matched) {
            Match match{1 + i, static_cast<std::uint32_t>(number(records, i * 8 + 4, 4, true))};
            if (kind == AssetKind::Resource) {
                match.resource_type = static_cast<std::uint32_t>(
                    number(metadata, resource_offset + (i - ebx) * 4, 4, true));
                match.rid = number(metadata, resource_offset + res * 20 + (i - ebx) * 8, 8, true);
            }
            matched = visit(strings.substr(offset, string_end - offset), match);
        }
    }
    return matched;
}

std::vector<TocChunkLocation> read_bundle_locations(ArchiveReader& archives,
                                                    const SuperbundleToc& superbundle,
                                                    const TocBundle& bundle, bool compact) {
    if (bundle.size == 0) {
        return {};
    }
    if (bundle.size > max_bundle_size) {
        throw std::runtime_error("bundle region exceeds size limit in " + superbundle.name);
    }
    const bool inline_region = bundle.load_flag == 1;
    const auto& file = inline_region ? superbundle.file : superbundle.external_bundle_file;
    if (file.empty()) {
        throw std::runtime_error("external bundle file required for " + superbundle.file.string());
    }
    const auto offset = inline_region ? toc_envelope_size + bundle.offset : bundle.offset;
    return bundle_locations(archives.read(file, offset, bundle.size), compact);
}

// Visit candidates in resolution order. A missing location is a tombstone and
// claims the key just like a live record. The visitor can stop at any winner.
struct InstalledAsset {
    AssetKind kind;
    std::optional<TocChunkLocation> location;
    std::optional<std::uint32_t> decoded_size;
    std::string_view superbundle;
    std::string_view bundle;
    std::uint32_t resource_type = 0;
};

template <typename Visitor, typename Checkpoint>
void resolve_installed_assets(ArchiveReader& archives, const GameTocs& tocs, bool compact,
                              std::optional<AssetKind> kind_filter, std::string_view key_filter,
                              Visitor visit, Checkpoint checkpoint,
                              std::optional<std::uint64_t> resource_id = std::nullopt) {
    std::set<std::pair<AssetKind, std::string>> seen;
    // Keys are normalized names or the 16 raw GUID bytes.
    const auto emit = [&](std::string_view key, const InstalledAsset& asset) {
        const bool first = kind_filter ? key == key_filter : seen.emplace(asset.kind, key).second;
        return first && visit(key, asset);
    };

    for (const auto* layer : {&tocs.patch, &tocs.base}) {
        if (!kind_filter || *kind_filter == AssetKind::Chunk) {
            // Every TOC chunk in this layer precedes every bundle-local chunk.
            for (const auto& superbundle : *layer) {
                checkpoint();
                if (!superbundle.toc) {
                    continue;
                }
                for (const auto& chunk : superbundle.toc->chunks) {
                    const std::string_view key{reinterpret_cast<const char*>(chunk.guid.bytes.data()),
                                               chunk.guid.bytes.size()};
                    if (emit(key, {AssetKind::Chunk, chunk.location, std::nullopt, superbundle.name, {}})) {
                        return;
                    }
                }
            }
        }
        for (const auto& superbundle : *layer) {
            if (!superbundle.toc) {
                continue;
            }
            for (const auto& bundle : superbundle.toc->bundles) {
                checkpoint();
                const auto locations = read_bundle_locations(archives, superbundle, bundle, compact);
                if (locations.empty()) {
                    continue;
                }
                const auto metadata = archives.read_cas(locations.front(), max_bundle_size);
                for (const auto kind : {AssetKind::Ebx, AssetKind::Resource, AssetKind::Chunk}) {
                    if (kind_filter && kind != *kind_filter) {
                        continue;
                    }
                    if (visit_metadata(metadata, locations.size(), kind, [&](std::string_view name, Match match) {
                        const InstalledAsset asset{kind, locations[match.index], match.size,
                                                   superbundle.name, bundle.name, match.resource_type};
                        if (resource_id) {
                            return match.rid == *resource_id && visit(name, asset);
                        }
                        if (kind == AssetKind::Chunk || (kind_filter && name == key_filter)) {
                            return emit(name, asset);
                        }
                        if (kind_filter && name.size() != key_filter.size()) {
                            return false;
                        }
                        return emit(normalized_name(name), asset);
                    })) {
                        return;
                    }
                }
            }
        }
    }
}

std::vector<char> decode_asset(ArchiveReader& archives, const InstalledAsset& asset) {
    return archives.decode(archives.read_cas(*asset.location, max_asset_size), asset.decoded_size);
}

}  // namespace

core::Result<ExtractedAsset> FrostbiteAssetManager::read_asset(AssetKind kind, std::string_view name) const {
    return read_asset(kind, name, std::nullopt);
}

core::Result<ExtractedAsset> FrostbiteAssetManager::read_resource(std::uint64_t rid) const {
    return read_asset(AssetKind::Resource, {}, rid);
}

core::Result<ExtractedAsset> FrostbiteAssetManager::read_chunk(const io::Guid& guid) const {
    return read_asset(AssetKind::Chunk, format_guid(guid.bytes));
}

core::Result<ExtractedAsset> FrostbiteAssetManager::read_asset(
    AssetKind kind, std::string_view name, std::optional<std::uint64_t> rid) const {
    if (game_root_.empty()) {
        return core::Status::Error("load a game installation before extracting assets");
    }
    try {
        const auto key = normalized_name(name);
        const auto guid = kind == AssetKind::Chunk ? parse_guid(key) : io::Guid{};
        const std::string_view lookup_key = kind == AssetKind::Chunk
            ? std::string_view{reinterpret_cast<const char*>(guid.bytes.data()), guid.bytes.size()}
            : std::string_view{key};
        const bool compact = layout_.layout_kind() == BuildLayoutKind::LegacyCompactCatalog;
        ArchiveReader archives(game_root_, layout_);
        std::optional<InstalledAsset> result;
        resolve_installed_assets(archives, tocs_, compact, kind, lookup_key,
            [&](std::string_view, const InstalledAsset& asset) {
                result = asset;
                return true;
            }, [] {}, rid);
        if (!result) {
            return core::Status::Error("asset not found: " + (rid ? std::to_string(*rid) : std::string(name)));
        }
        if (!result->location) {
            return core::Status::Error("chunk removed from this game layer");
        }
        return ExtractedAsset{decode_asset(archives, *result), std::string(result->superbundle),
                              std::string(result->bundle), result->location->size, result->resource_type};
    } catch (const std::runtime_error& error) {
        return core::Status::Error(error.what());
    }
}

core::Result<AssetIndex> FrostbiteAssetManager::index_assets(
    std::stop_token stop, AssetIndexDetail detail) const {
    if (game_root_.empty()) {
        return core::Status::Error("load a game installation before indexing assets");
    }
    try {
        const auto check_cancelled = [&] {
            if (stop.stop_requested()) {
                throw std::runtime_error("asset indexing cancelled");
            }
        };
        const bool compact = layout_.layout_kind() == BuildLayoutKind::LegacyCompactCatalog;
        ArchiveReader archives(game_root_, layout_);
        AssetIndex index;
        const auto add_record = [&](std::string_view key, const InstalledAsset& asset) {
            if (!asset.location) {
                return false;
            }
            auto name = asset.kind == AssetKind::Chunk
                ? format_guid(std::span<const std::uint8_t, 16>{
                      reinterpret_cast<const std::uint8_t*>(key.data()), 16})
                : std::string(key);
            auto& record = index.records.emplace_back(
                IndexedAsset{asset.kind, std::move(name), asset.location->size, {}});
            if (asset.kind == AssetKind::Ebx && detail == AssetIndexDetail::EbxTypes && !stop.stop_requested()) {
                try {
                    record.type = read_ebx_root_type(decode_asset(archives, asset));
                } catch (const ArchiveReadError&) {
                    index.ebx_type_reads_complete = false;
                } catch (const std::runtime_error&) {
                    // An unreadable payload can still be listed from bundle metadata.
                }
            }
            return false;
        };
        resolve_installed_assets(archives, tocs_, compact, std::nullopt, {}, add_record, check_cancelled);
        check_cancelled();
        for (const auto* layer : {&tocs_.patch, &tocs_.base}) {
            index.superbundle_count += layer->size();
            for (const auto& superbundle : *layer) {
                if (superbundle.toc) {
                    index.bundle_count += superbundle.toc->bundles.size();
                }
            }
        }
        return index;
    } catch (const std::runtime_error& error) {
        return core::Status::Error(error.what());
    }
}

}  // namespace reskate::sdk
