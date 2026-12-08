#include "reskate/sdk/texture.hpp"

#define BCDEC_IMPLEMENTATION
#include <bcdec.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <numeric>
#include <span>

namespace reskate::sdk {
namespace {

struct Format {
    std::string_view name;
    int block_bytes;
    void (*decode)(const void*, void*, int) = nullptr;
};

void decode_bc4(const void* input, void* output, int pitch) {
    std::array<std::uint8_t, 16> red;
    bcdec_bc4(input, red.data(), 4);
    for (int y = 0; y < 4; ++y) {
        for (int x = 0; x < 4; ++x) {
            const auto value = red[y * 4 + x];
            const std::array<std::uint8_t, 4> pixel{value, value, value, 255};
            std::memcpy(static_cast<std::uint8_t*>(output) + y * pitch + x * 4, pixel.data(), pixel.size());
        }
    }
}

void decode_bc5(const void* input, void* output, int pitch) {
    std::array<std::uint8_t, 32> rg;
    bcdec_bc5(input, rg.data(), 8);
    for (int y = 0; y < 4; ++y) {
        for (int x = 0; x < 4; ++x) {
            const auto channel = y * 8 + x * 2;
            const std::array<std::uint8_t, 4> pixel{rg[channel], rg[channel + 1], 0, 255};
            std::memcpy(static_cast<std::uint8_t*>(output) + y * pitch + x * 4, pixel.data(), pixel.size());
        }
    }
}

Format texture_format(unsigned id) {
    switch (id) {
    case 18: case 20: return {"RGBA8", 4};
    case 23: case 24: return {"BGRA8", 4};
    case 54: case 55: case 56: case 57: return {"BC1", 8, bcdec_bc1};
    case 58: case 59: return {"BC2", 16, bcdec_bc2};
    case 60: case 61: return {"BC3", 16, bcdec_bc3};
    case 62: case 63: return {"BC4", 8, decode_bc4};
    case 64: case 65: return {"BC5", 16, decode_bc5};
    case 66: case 67: return {"BC7", 16, bcdec_bc7};
    default: return {};
    }
}

unsigned little_endian(std::span<const char> bytes, std::size_t offset, int size) {
    unsigned value = 0;
    for (int i = 0; i < size; ++i) {
        value |= static_cast<unsigned>(static_cast<unsigned char>(bytes[offset + i])) << (8 * i);
    }
    return value;
}

}  // namespace

core::Result<TexturePreview> read_texture_preview(
    const FrostbiteAssetManager& manager, const ExtractedAsset& resource, std::stop_token stop) {
    const std::span<const char> header = resource.bytes;
    if (resource.resource_type != texture_resource_type || header.size() != 180) {
        return core::Status::Error("Unsupported texture resource header.");
    }
    // Extended Skate texture header. Sizes describe one slice and the chunk is mip-major.
    const auto kind = little_endian(header, 0x08, 4);
    const auto format_id = little_endian(header, 0x0c, 4);
    const auto format = texture_format(format_id);
    const int width = little_endian(header, 0x16, 2);
    const int height = little_endian(header, 0x18, 2);
    const int slices = little_endian(header, 0x1c, 2);
    const int mip_count = little_endian(header, 0x1e, 1);
    const int first_mip = little_endian(header, 0x1f, 1);
    if (kind == 2 || kind > 3) {
        return core::Status::Error("Unsupported texture dimension.");
    }
    if (width < 1 || width > 16384 || height < 1 || height > 16384 ||
        slices < 1 || mip_count < 1 || mip_count > 15 || first_mip >= mip_count) {
        return core::Status::Error("Invalid texture dimensions or mip range.");
    }
    if (format.name.empty()) {
        return core::Status::Error("Unsupported Frostbite texture format " + std::to_string(format_id) + ".");
    }

    std::array<std::size_t, 15> sizes{};
    for (int i = 0; i < mip_count; ++i) {
        sizes[i] = little_endian(header, 0x38 + i * 4, 4);
    }
    if (stop.stop_requested()) {
        return core::Status::Error("Texture preview cancelled.");
    }
    io::Guid guid;
    std::memcpy(guid.bytes.data(), header.data() + 0x28, guid.bytes.size());
    const auto chunk = manager.read_chunk(guid);
    if (!chunk) {
        return chunk.status();
    }
    const std::span<const char> data = chunk.value().bytes;
    const auto full_slice_size = std::accumulate(sizes.begin(), sizes.end(), std::uint64_t{0});
    const int stored_mip = data.size() / slices >= full_slice_size ? 0 : first_mip;
    int mip = stored_mip;
    constexpr int max_preview_side = 2048;
    while (mip + 1 < mip_count && (std::max(width, height) >> mip) > max_preview_side) {
        ++mip;
    }
    const int preview_width = std::max(1, width >> mip);
    const int preview_height = std::max(1, height >> mip);
    if (std::max(preview_width, preview_height) > max_preview_side) {
        return core::Status::Error("Texture has no stored mip small enough to preview.");
    }
    const auto offset = std::accumulate(sizes.begin() + stored_mip, sizes.begin() + mip, std::uint64_t{0}) * slices;
    const int block_side = format.decode ? 4 : 1;
    const int columns = (preview_width + block_side - 1) / block_side;
    const int rows = (preview_height + block_side - 1) / block_side;
    const auto size = static_cast<std::size_t>(columns) * rows * format.block_bytes;
    if (size != sizes[mip] || offset > data.size() || size > data.size() - offset) {
        return core::Status::Error("Texture chunk does not contain the expected mip data.");
    }

    TexturePreview image{preview_width, preview_height, width, height, mip, mip_count, slices, format.name, {}};
    image.bgra.resize(static_cast<std::size_t>(preview_width) * preview_height * 4);
    const auto* pixels = data.data() + offset;
    const bool bgra = format.name == "BGRA8";
    for (int y = 0; y < rows; ++y) {
        if (stop.stop_requested()) {
            return core::Status::Error("Texture preview cancelled.");
        }
        for (int x = 0; x < columns; ++x, pixels += format.block_bytes) {
            alignas(8) std::array<std::uint8_t, 64> rgba;
            if (format.decode) {
                alignas(8) std::array<char, 16> compressed;
                std::memcpy(compressed.data(), pixels, format.block_bytes);
                format.decode(compressed.data(), rgba.data(), 16);
            } else {
                std::memcpy(rgba.data(), pixels, 4);
            }
            for (int dy = 0; dy < block_side && y * block_side + dy < preview_height; ++dy) {
                for (int dx = 0; dx < block_side && x * block_side + dx < preview_width; ++dx) {
                    const auto* source = rgba.data() + (dy * block_side + dx) * 4;
                    auto* dest = image.bgra.data() +
                        ((y * block_side + dy) * preview_width + x * block_side + dx) * 4;
                    dest[0] = source[bgra ? 0 : 2];
                    dest[1] = source[1];
                    dest[2] = source[bgra ? 2 : 0];
                    dest[3] = source[3];
                }
            }
        }
    }
    return image;
}

}  // namespace reskate::sdk
