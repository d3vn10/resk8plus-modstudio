#include "reskate/sdk/sdk.hpp"

#include "reskate/sdk/ebx.hpp"

#include <windows.h>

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
                throw std::runtime_error("cannot open archive " + path.string());
            }
            file.size = static_cast<std::uint64_t>(end);
        }
        if (offset > file.size || size > file.size - offset) {
            throw std::runtime_error("range exceeds archive " + path.string());
        }
        std::string bytes(size, '\0');
        file.stream.seekg(static_cast<std::streamoff>(offset));
        if (!file.stream.read(bytes.data(), static_cast<std::streamsize>(size))) {
            throw std::runtime_error("could not read archive " + path.string());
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
            const auto decoded_size = number(encoded, 0, 4) & 0xffffff;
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
            if (codec == 0) {
                std::ranges::copy(block, result.begin() + start);
            } else if (codec == 0x11 || codec == 0x15) {
                if (decompress_oodle(block, result.data() + start, decoded_size) !=
                    static_cast<std::ptrdiff_t>(decoded_size)) {
                    throw std::runtime_error("Oodle CAS decompression failed");
                }
            } else {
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
};

template <typename Visitor>
void visit_metadata(std::string_view metadata, std::size_t location_count, AssetKind kind,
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
    if (kind == AssetKind::Chunk) {
        const auto table = slice(metadata, 36 + total * 20 + records.size() + res * 28, chunks * 24);
        for (auto i = chunks; i-- > 0;) {
            const auto entry = table.substr(i * 24, 16);
            visit(entry, Match{1 + ebx + res + i, std::nullopt});
        }
        return;
    }
    const auto strings = metadata.substr(strings_offset);
    const auto first = kind == AssetKind::Ebx ? 0 : ebx;
    const auto end = kind == AssetKind::Ebx ? ebx : ebx + res;
    for (auto i = end; i-- > first;) {
        const auto offset = number(records, i * 8, 4, true);
        if (offset >= strings.size()) {
            throw std::runtime_error("binary bundle asset name offset exceeds string table");
        }
        const auto string_end = strings.find('\0', offset);
        if (string_end == std::string_view::npos) {
            throw std::runtime_error("unterminated binary bundle asset name");
        }
        visit(strings.substr(offset, string_end - offset),
              Match{1 + i, static_cast<std::uint32_t>(number(records, i * 8 + 4, 4, true))});
    }
}

std::optional<Match> find_in_metadata(std::string_view metadata, std::size_t location_count,
                                      AssetKind kind, std::string_view name, const io::Guid& guid) {
    std::optional<Match> found;
    visit_metadata(metadata, location_count, kind, [&](std::string_view candidate, Match match) {
        if (found) {
            return;
        }
        const bool matches = kind == AssetKind::Chunk
            ? std::ranges::equal(candidate, guid.bytes, [](char a, std::uint8_t b) {
                  return static_cast<std::uint8_t>(a) == b;
              })
            : candidate == name || (candidate.size() == name.size() && normalized_name(candidate) == name);
        if (matches) {
            found = match;
        }
    });
    return found;
}

std::vector<TocChunkLocation> read_bundle_locations(ArchiveReader& archives,
                                                    const SuperbundleToc& superbundle,
                                                    const TocBundle& bundle, bool compact) {
    if (bundle.size == 0) {
        return {};
    }
    if (bundle.load_flag != 1 || bundle.size > max_bundle_size) {
        throw std::runtime_error("unsupported bundle region in " + superbundle.name);
    }
    return bundle_locations(archives.read(
        superbundle.file, toc_envelope_size + bundle.offset, bundle.size), compact);
}

}  // namespace

core::Result<ExtractedAsset> FrostbiteAssetManager::read_asset(AssetKind kind, std::string_view name) const {
    if (game_root_.empty()) {
        return core::Status::Error("load a game installation before extracting assets");
    }
    try {
        const auto key = normalized_name(name);
        const auto guid = kind == AssetKind::Chunk ? parse_guid(key) : io::Guid{};
        const bool compact = layout_.layout_kind() == BuildLayoutKind::LegacyCompactCatalog;
        ArchiveReader archives(game_root_, layout_);
        for (const auto* layer : {&tocs_.patch, &tocs_.base}) {
            if (kind == AssetKind::Chunk) {
                for (const auto& superbundle : *layer) {
                    if (!superbundle.toc) {
                        continue;
                    }
                    for (const auto& chunk : superbundle.toc->chunks) {
                        if (chunk.guid.bytes == guid.bytes) {
                            if (!chunk.location) {
                                return core::Status::Error("chunk removed from this game layer");
                            }
                            auto decoded = archives.decode(
                                archives.read_cas(*chunk.location, max_asset_size), std::nullopt);
                            return ExtractedAsset{std::move(decoded), superbundle.name, {}, chunk.location->size};
                        }
                    }
                }
            }
            for (const auto& superbundle : *layer) {
                if (!superbundle.toc) {
                    continue;
                }
                for (const auto& bundle : superbundle.toc->bundles) {
                    const auto locations = read_bundle_locations(archives, superbundle, bundle, compact);
                    if (locations.empty()) {
                        continue;
                    }
                    const auto metadata = archives.read_cas(locations.front(), max_bundle_size);
                    if (const auto match = find_in_metadata(metadata, locations.size(), kind, key, guid)) {
                        const auto location = locations[match->index];
                        auto decoded = archives.decode(archives.read_cas(location, max_asset_size), match->size);
                        return ExtractedAsset{std::move(decoded), superbundle.name, bundle.name, location.size};
                    }
                }
            }
        }
        return core::Status::Error("asset not found: " + std::string(name));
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
        const bool compact = layout_.layout_kind() == BuildLayoutKind::LegacyCompactCatalog;
        ArchiveReader archives(game_root_, layout_);
        std::set<std::pair<AssetKind, std::string>> seen;
        AssetIndex index;
        const auto add = [&](AssetKind kind, std::string name, std::optional<std::uint32_t> size) {
            if (!seen.emplace(kind, name).second || !size) {
                return false;
            }
            index.records.push_back({kind, std::move(name), *size, {}});
            return true;
        };
        for (const auto* layer : {&tocs_.patch, &tocs_.base}) {
            index.superbundle_count += layer->size();
            // The TOC chunk table takes precedence over bundle-local chunks in the same layer.
            for (const auto& superbundle : *layer) {
                if (stop.stop_requested()) {
                    return core::Status::Error("asset indexing cancelled");
                }
                if (!superbundle.toc) {
                    continue;
                }
                for (const auto& chunk : superbundle.toc->chunks) {
                    add(AssetKind::Chunk, format_guid(chunk.guid.bytes),
                        chunk.location ? std::optional{chunk.location->size} : std::nullopt);
                }
            }
            for (const auto& superbundle : *layer) {
                if (!superbundle.toc) {
                    continue;
                }
                index.bundle_count += superbundle.toc->bundles.size();
                for (const auto& bundle : superbundle.toc->bundles) {
                    if (stop.stop_requested()) {
                        return core::Status::Error("asset indexing cancelled");
                    }
                    const auto locations = read_bundle_locations(archives, superbundle, bundle, compact);
                    if (locations.empty()) {
                        continue;
                    }
                    const auto metadata = archives.read_cas(locations.front(), max_bundle_size);
                    for (const auto kind : {AssetKind::Ebx, AssetKind::Resource, AssetKind::Chunk}) {
                        visit_metadata(metadata, locations.size(), kind, [&](std::string_view name, Match match) {
                            if (kind == AssetKind::Chunk) {
                                const std::span<const std::uint8_t, 16> bytes{
                                    reinterpret_cast<const std::uint8_t*>(name.data()), 16};
                                add(kind, format_guid(bytes), locations[match.index].size);
                            } else {
                                const auto location = locations[match.index];
                                if (add(kind, normalized_name(name), location.size) && kind == AssetKind::Ebx &&
                                    detail == AssetIndexDetail::EbxTypes && !stop.stop_requested()) {
                                    try {
                                        const auto bytes = archives.decode(
                                            archives.read_cas(location, max_asset_size), match.size);
                                        index.records.back().type = read_ebx_root_type(bytes);
                                    } catch (const std::runtime_error&) {
                                        // An unreadable payload can still be listed from bundle metadata.
                                    }
                                }
                            }
                        });
                    }
                }
            }
        }
        if (stop.stop_requested()) {
            return core::Status::Error("asset indexing cancelled");
        }
        return index;
    } catch (const std::runtime_error& error) {
        return core::Status::Error(error.what());
    }
}

}  // namespace reskate::sdk
