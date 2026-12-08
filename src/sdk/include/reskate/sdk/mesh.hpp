#pragma once

#include "reskate/sdk/sdk.hpp"

namespace reskate::sdk {

inline constexpr std::uint32_t mesh_set_resource_type = 0x49b156d4;

struct MeshSection {
    std::string material_name;
    std::uint64_t material_key;
    std::vector<std::array<float, 3>> positions;
    // Triangle-list indices relative to this section's positions.
    std::vector<std::uint32_t> indices;
};

struct MeshLod {
    std::size_t lod_count;
    // MeshSet bounds shared across LODs.
    std::array<float, 3> bounds_min;
    std::array<float, 3> bounds_max;
    std::vector<MeshSection> sections;
};

/// Decodes positions and triangles from a supported chunk-backed rigid or bind-pose skinned MeshSet LOD.
[[nodiscard]] core::Result<MeshLod> read_mesh_lod(
    const FrostbiteAssetManager& manager, const ExtractedAsset& resource,
    std::size_t lod_index, std::stop_token stop = {});

}  // namespace reskate::sdk
