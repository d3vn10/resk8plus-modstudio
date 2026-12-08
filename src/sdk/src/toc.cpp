#include "reskate/sdk/sdk.hpp"

#include <algorithm>
#include <fstream>
#include <stdexcept>
#include <string_view>

namespace reskate::sdk {
namespace {

constexpr std::size_t envelope_size = 0x22c;
constexpr std::uint32_t compressed_names = 4;

std::uint32_t be32(std::string_view data, std::size_t offset) {
    std::uint32_t result = 0;
    for (unsigned i = 0; i < 4; ++i) {
        result = (result << 8) | static_cast<std::uint8_t>(data[offset + i]);
    }
    return result;
}

std::uint64_t be64(std::string_view data, std::size_t offset) {
    return (static_cast<std::uint64_t>(be32(data, offset)) << 32) | be32(data, offset + 4);
}

std::string_view table(std::string_view body, std::size_t offset, std::size_t count,
                       std::size_t stride, std::size_t header_size) {
    if (count == 0) {
        return {};
    }
    if (offset < header_size || offset > body.size() || count > (body.size() - offset) / stride) {
        throw std::runtime_error("TOC table is outside the file");
    }
    return body.substr(offset, count * stride);
}

class HuffmanNames {
public:
    HuffmanNames(std::string_view words, std::string_view edges) : words_(words) {
        if (edges.empty() || edges.size() % 8 != 0) {
            throw std::runtime_error("invalid TOC Huffman table size");
        }
        for (std::size_t offset = 0; offset < edges.size(); offset += 8) {
            const Branch branch{be32(edges, offset), be32(edges, offset + 4)};
            for (const auto child : branch) {
                const bool leaf = child >= 0xffffff00u;
                if (!leaf && child >= branches_.size()) {
                    throw std::runtime_error("invalid TOC Huffman branch reference");
                }
            }
            branches_.push_back(branch);
        }
    }

    std::string decode(std::size_t bit) const {
        const std::size_t bit_count = words_.size() * 8;
        std::string name;
        auto node = static_cast<std::uint32_t>(branches_.size() - 1);
        for (; bit < bit_count; ++bit) {
            const auto word = be32(words_, (bit / 32) * 4);
            node = branches_[node][(word >> (bit % 32)) & 1u];
            if (node < 0xffffff00u) {
                continue;
            }
            const auto character = static_cast<std::uint8_t>(~node);
            if (character == 0) {
                return name;
            }
            if (name.size() == 4096) {
                throw std::runtime_error("TOC Huffman name exceeds 4096 bytes");
            }
            name.push_back(static_cast<char>(character));
            node = static_cast<std::uint32_t>(branches_.size() - 1);
        }
        throw std::runtime_error("unterminated TOC Huffman name");
    }

private:
    using Branch = std::array<std::uint32_t, 2>;
    std::string_view words_;
    std::vector<Branch> branches_;
};

std::string plain_name(std::string_view strings, std::size_t offset) {
    if (offset >= strings.size()) {
        throw std::runtime_error("TOC name offset is outside the file");
    }
    const auto name = strings.substr(offset, 4097);
    const auto end = name.find('\0');
    if (end == std::string_view::npos) {
        throw std::runtime_error("unterminated or oversized TOC name");
    }
    return std::string(name.substr(0, end));
}

BinaryToc parse_toc(std::string_view file, BuildLayoutKind layout_kind) {
    if (file.size() < envelope_size + 48 ||
        (be32(file, 0) != 0x00d1ce01 && be32(file, 0) != 0x00d1ce03)) {
        throw std::runtime_error("invalid binary TOC envelope");
    }
    const auto body = file.substr(envelope_size);
    BinaryToc result;
    result.flags = be32(body, 44);
    const bool compressed = (result.flags & compressed_names) != 0;
    const std::size_t header_size = compressed ? 60 : 48;
    if (body.size() < header_size) {
        throw std::runtime_error("truncated binary TOC header");
    }
    const auto bundle_count = be32(body, 8);
    const auto chunk_count = be32(body, 20);
    const auto names_offset = be32(body, 32);
    const bool compact = layout_kind == BuildLayoutKind::LegacyCompactCatalog;
    const std::size_t locator_size = compact ? 12 : 16;
    const auto bundles = table(body, be32(body, 4), bundle_count, 16, header_size);
    const auto guids = table(body, be32(body, 16), chunk_count, 20, header_size);
    const auto locations = table(body, be32(body, 36), be32(body, 40), 4, header_size);
    if (locations.size() % locator_size != 0) {
        throw std::runtime_error("invalid TOC chunk location table size");
    }
    // Hash tables share record order with the corresponding entries. Enumeration only needs their bounds.
    table(body, be32(body, 0), bundle_count, 4, header_size);
    table(body, be32(body, 12), chunk_count, 4, header_size);
    std::optional<HuffmanNames> huffman;
    std::string_view strings;
    if (bundle_count != 0) {
        if (compressed) {
            huffman.emplace(table(body, names_offset, be32(body, 48), 4, header_size),
                            table(body, be32(body, 56), be32(body, 52), 4, header_size));
        } else {
            if (names_offset < header_size || names_offset >= body.size()) {
                throw std::runtime_error("TOC string table is outside the file");
            }
            strings = body.substr(names_offset);
        }
    }
    result.bundles.reserve(bundle_count);
    for (std::size_t offset = 0; offset < bundles.size(); offset += 16) {
        const auto name_offset = be32(bundles, offset);
        const auto packed_size = be32(bundles, offset + 4);
        const auto location = be64(bundles, offset + 8);
        if (packed_size == 0xffffffffu || location == 0xffffffffffffffffull) {
            continue; // A deleted bundle has no region to index.
        }
        const auto size = packed_size & 0x3fffffffu;
        const auto load_flag = static_cast<std::uint8_t>(packed_size >> 30);
        // Inline regions are relative to the TOC body. External offsets are resolved by the bundle reader.
        if (load_flag == 1 && (location > body.size() || size > body.size() - location)) {
            throw std::runtime_error("inline TOC bundle region is outside the file");
        }
        auto name = huffman ? huffman->decode(name_offset) : plain_name(strings, name_offset);
        if (name.empty()) {
            throw std::runtime_error("empty TOC bundle name");
        }
        result.bundles.push_back({std::move(name), location, size, load_flag});
    }

    result.chunks.reserve(chunk_count);
    for (std::size_t offset = 0; offset < guids.size(); offset += 20) {
        TocChunk chunk;
        std::ranges::reverse_copy(guids.substr(offset, 16), chunk.guid.bytes.begin());
        const auto index = be32(guids, offset + 16);
        if (index != 0xffffffffu) {
            const auto word = index & 0xffffffu;
            const auto location = static_cast<std::size_t>(word) * 4;
            if (location % locator_size != 0 || location > locations.size() ||
                locations.size() - location < locator_size) {
                throw std::runtime_error("invalid TOC chunk location");
            }
            const auto id = compact ? be32(locations, location) : be64(locations, location);
            const auto range = location + locator_size - 8;
            chunk.location = TocChunkLocation{
                id, be32(locations, range), be32(locations, range + 4)};
        }
        result.chunks.push_back(chunk);
    }
    return result;
}

core::Status toc_error(const std::filesystem::path& path, std::string_view message) {
    const auto utf8 = path.generic_u8string();
    return core::Status::Error(std::string(utf8.begin(), utf8.end()) + ": " + std::string(message));
}

core::Result<std::vector<SuperbundleToc>> read_layer(const std::filesystem::path& layer,
                                                    const LayoutManifest& manifest,
                                                    BuildLayoutKind layout_kind) {
    std::vector<SuperbundleToc> result;
    result.reserve(manifest.superbundles.size());
    for (const auto& name : manifest.superbundles) {
        const std::filesystem::path relative(std::u8string(name.begin(), name.end()));
        if (relative.has_root_path() || name.find_first_of(":\\") != std::string::npos ||
            std::ranges::any_of(relative, [](const auto& part) { return part == ".." || part == "."; })) {
            return toc_error(layer, "invalid superbundle path");
        }
        auto path = layer / relative;
        path += ".toc";
        std::error_code ec;
        const auto status = std::filesystem::status(path, ec);
        if (status.type() == std::filesystem::file_type::not_found) {
            result.push_back({name, std::nullopt, path, {}});
            continue;
        }
        if (ec || !std::filesystem::is_regular_file(status)) {
            return toc_error(path, "TOC must be an accessible regular file");
        }
        auto toc = read_binary_toc(path, layout_kind);
        if (!toc) {
            return toc.status();
        }
        result.push_back({name, std::move(toc).value(), path, {}});
    }
    return result;
}

}  // namespace

core::Result<BinaryToc> read_binary_toc(const std::filesystem::path& file, BuildLayoutKind layout_kind) {
    constexpr std::streamoff max_toc_size = 256 * 1024 * 1024;
    std::ifstream stream(file, std::ios::binary | std::ios::ate);
    const auto size = stream.tellg();
    if (size < 0 || size > max_toc_size) {
        return toc_error(file, "cannot open TOC or TOC exceeds 256 MiB");
    }
    std::string bytes(static_cast<std::size_t>(size), '\0');
    stream.seekg(0);
    if (!stream.read(bytes.data(), static_cast<std::streamsize>(bytes.size()))) {
        return toc_error(file, "could not read TOC");
    }
    try {
        return parse_toc(bytes, layout_kind);
    } catch (const std::runtime_error& error) {
        return toc_error(file, error.what());
    }
}

core::Result<GameTocs> read_game_tocs(const std::filesystem::path& game_root, const GameLayout& layout) {
    const auto kind = layout.layout_kind();
    auto base = read_layer(game_root / "Data", layout.base, kind);
    if (!base) {
        return base.status();
    }
    GameTocs result{std::move(base).value(), {}};
    if (layout.patch) {
        auto patch = read_layer(game_root / "Patch", *layout.patch, kind);
        if (!patch) {
            return patch.status();
        }
        result.patch = std::move(patch).value();
    }
    return result;
}

}  // namespace reskate::sdk
