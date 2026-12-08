#pragma once

#include "reskate/sdk/sdk.hpp"

namespace reskate::sdk {

inline constexpr std::uint32_t texture_resource_type = 0x6bde20ba;

struct TexturePreview {
    int width;
    int height;
    int source_width;
    int source_height;
    int mip;
    int mip_count;
    int slices;
    std::string_view format;
    std::vector<std::uint8_t> bgra;
};

/// Reads the first slice (or cubemap face) at a mip suitable for on-screen display.
[[nodiscard]] core::Result<TexturePreview> read_texture_preview(
    const FrostbiteAssetManager& manager, const ExtractedAsset& resource, std::stop_token stop = {});

}  // namespace reskate::sdk
