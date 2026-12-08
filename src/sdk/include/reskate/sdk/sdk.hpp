#pragma once

#include "reskate/core/status.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace reskate::sdk {

namespace io {
struct Guid {
    std::array<std::uint8_t, 16> bytes{};
};
}  // namespace io

enum class BuildLayoutKind : std::uint8_t {
    AutoDetect = 0,
    PersistentCatalog = 1,
    LegacyCompactCatalog = 2,
};

/// Installation fingerprint and manifest-derived catalog layout.
struct BuildProfile {
    // Lowercase SHA-256 of Skate.exe, or "default" if unavailable.
    std::string build_id = "default";
    BuildLayoutKind layout_kind = BuildLayoutKind::AutoDetect;
};

struct LayoutManifest {
    std::vector<std::string> superbundles;
    std::optional<std::uint32_t> head;
    BuildLayoutKind layout_kind = BuildLayoutKind::AutoDetect;
    struct Catalog {
        std::uint32_t id;
        std::filesystem::path directory;
    };
    std::vector<Catalog> catalogs;
};

struct GameLayout {
    LayoutManifest base;
    std::optional<LayoutManifest> patch;

    [[nodiscard]] BuildLayoutKind layout_kind() const noexcept {
        if (patch && patch->layout_kind == BuildLayoutKind::PersistentCatalog) {
            return BuildLayoutKind::PersistentCatalog;
        }
        return base.layout_kind;
    }
};

/// Read installation manifests, preserving the source layer for subsequent TOC lookup.
[[nodiscard]] core::Result<GameLayout> read_game_layout(
    const std::filesystem::path& game_root, bool include_patch = true);

struct TocBundle {
    std::string name;
    std::uint64_t offset = 0;
    std::uint32_t size = 0;
    std::uint8_t load_flag = 0;
};

struct TocChunkLocation {
    // The stored identifier, zero-extended for a compact catalog.
    std::uint64_t cas_id = 0;
    std::uint32_t offset = 0;
    std::uint32_t size = 0;
};

struct TocChunk {
    io::Guid guid;
    std::optional<TocChunkLocation> location; // Absent for a removal record.
};

struct BinaryToc {
    std::uint32_t flags = 0;
    std::vector<TocBundle> bundles;
    std::vector<TocChunk> chunks;
};

struct SuperbundleToc {
    std::string name;
    std::optional<BinaryToc> toc; // A declared superbundle can be absent from the layer.
    std::filesystem::path file;
    std::filesystem::path external_bundle_file;
};

struct GameTocs {
    std::vector<SuperbundleToc> base;
    std::vector<SuperbundleToc> patch;
};

[[nodiscard]] core::Result<BinaryToc> read_binary_toc(
    const std::filesystem::path& file,
    BuildLayoutKind layout_kind = BuildLayoutKind::PersistentCatalog);
[[nodiscard]] core::Result<GameTocs> read_game_tocs(
    const std::filesystem::path& game_root, const GameLayout& layout);

/// Fingerprints Skate.exe when available and reads the base manifest's layout kind.
BuildProfile detect_build_profile(const std::filesystem::path& game_root);
[[nodiscard]] std::optional<std::string> executable_fingerprint(const std::filesystem::path& game_root);

enum class AssetKind { Ebx, Resource, Chunk };

struct IndexedAsset {
    AssetKind kind;
    std::string name;
    std::uint32_t encoded_size;
    std::string type;
};

enum class AssetIndexDetail { MetadataOnly, EbxTypes };

struct AssetIndex {
    std::vector<IndexedAsset> records;
    std::size_t superbundle_count = 0;
    std::size_t bundle_count = 0;
    bool ebx_type_reads_complete = true;
};

struct ExtractedAsset {
    std::vector<char> bytes;
    std::string superbundle;
    std::string bundle;
    std::uint32_t encoded_size;
    std::uint32_t resource_type = 0;
};

/// Frostbite asset index and archive access facade (Phase 2).
class FrostbiteAssetManager {
public:
    /// Keys are installation-relative TOC paths, such as Data/Win32/map.toc.
    /// Values are backing files, absolute or relative to the installation.
    using ExternalBundleFiles = std::map<std::filesystem::path, std::filesystem::path>;
    core::Status load(const std::filesystem::path& game_root, bool include_patch = true,
                      const ExternalBundleFiles& external_bundle_files = {});
    [[nodiscard]] const BuildProfile& profile() const noexcept { return profile_; }
    /// Enumerate effective assets, excluding removed chunks. EbxTypes reads winning EBX payloads.
    [[nodiscard]] core::Result<AssetIndex> index_assets(
        std::stop_token stop = {}, AssetIndexDetail detail = AssetIndexDetail::MetadataOnly) const;
    /// Read the effective asset by name, or by GUID for a chunk.
    [[nodiscard]] core::Result<ExtractedAsset> read_asset(AssetKind kind, std::string_view name) const;
    [[nodiscard]] core::Result<ExtractedAsset> read_resource(std::uint64_t rid) const;
    [[nodiscard]] core::Result<ExtractedAsset> read_chunk(const io::Guid& guid) const;

private:
    [[nodiscard]] core::Result<ExtractedAsset> read_asset(
        AssetKind kind, std::string_view name, std::optional<std::uint64_t> rid) const;
    BuildProfile profile_;
    std::filesystem::path game_root_;
    GameLayout layout_;
    GameTocs tocs_;
};

}  // namespace reskate::sdk
