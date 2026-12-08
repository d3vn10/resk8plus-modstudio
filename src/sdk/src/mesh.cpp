#include "reskate/sdk/mesh.hpp"

#include <bit>
#include <cmath>
#include <cstring>
#include <numeric>
#include <span>

namespace reskate::sdk {
namespace {

constexpr std::size_t header_size = 0xd0;
constexpr std::size_t lod_size = 0xb0;
constexpr std::size_t skinned_header_size = 0xe0;
constexpr std::size_t skinned_lod_size = 0xbc;
constexpr std::size_t section_size = 0x180;

std::uint64_t integer(std::span<const char> bytes, std::size_t at, unsigned width) {
    std::uint64_t value = 0;
    for (unsigned i = 0; i < width; ++i) {
        value |= static_cast<std::uint64_t>(static_cast<unsigned char>(bytes[at + i])) << (8 * i);
    }
    return value;
}

bool fits(std::span<const char> bytes, std::uint64_t offset, std::uint64_t length) {
    return offset <= bytes.size() && length <= bytes.size() - offset;
}

auto relocated(std::span<const char> bytes, std::size_t at) {
    // MeshSet pointer fields are relative to byte 16 of the resource.
    const auto relative = integer(bytes, at, 8);
    return relative < bytes.size() ? relative + 16 : bytes.size();
}

float position_component(std::span<const char> bytes, std::size_t offset, bool half) {
    if (!half) {
        return std::bit_cast<float>(static_cast<std::uint32_t>(integer(bytes, offset, 4)));
    }
    const auto bits = static_cast<unsigned>(integer(bytes, offset, 2));
    const auto exponent = (bits >> 10) & 31;
    const auto mantissa = bits & 1023;
    if (exponent == 31) {
        return std::bit_cast<float>(0x7f800000u | (mantissa << 13));
    }
    const float magnitude = exponent == 0
        ? std::ldexp(static_cast<float>(mantissa), -24)
        : std::ldexp(static_cast<float>(1024 + mantissa), static_cast<int>(exponent) - 25);
    return (bits & 0x8000) ? -magnitude : magnitude;
}

core::Result<MeshSection> decode_section(
    std::span<const char> resource, std::span<const char> section,
    std::span<const char> vertices, std::span<const char> indices,
    unsigned index_width, bool skinned, std::stop_token stop) {
    const auto vertex_count = integer(section, 0x2c, 4);
    const auto index_count = integer(section, 0x20, 4) * 3;
    const auto index_offset = integer(section, 0x24, 4) * index_width;
    const auto vertex_offset = integer(section, 0x28, 4);
    if (integer(section, 0x1f, 1) != 3 || !fits(indices, index_offset, index_count * index_width)) {
        return core::Status::Error("Invalid MeshSet triangle list or index range.");
    }
    const auto name_offset = relocated(resource, static_cast<std::size_t>(section.data() - resource.data()) + 8);
    if (!fits(resource, name_offset, 1)) {
        return core::Status::Error("Invalid MeshSet material name offset.");
    }
    const std::string_view name(resource.data() + name_offset, resource.size() - name_offset);
    const auto name_end = name.find('\0');
    if (name_end == std::string_view::npos) {
        return core::Status::Error("Unterminated MeshSet material name.");
    }
    MeshSection mesh{std::string(name.substr(0, name_end)), integer(section, 0x138, 8), {}, {}};
    if (vertex_count == 0 && index_count == 0) {
        return mesh;
    }

    const auto declaration = section.subspan(0x70, 100);
    const auto element_count = integer(declaration, 96, 1);
    const auto stream_count = integer(declaration, 97, 1);
    if (element_count > 16 || stream_count > 16) {
        return core::Status::Error("Invalid MeshSet vertex declaration counts.");
    }
    std::array<std::uint64_t, 16> strides{};
    for (std::size_t stream = 0; stream < stream_count; ++stream) {
        strides[stream] = integer(declaration, 64 + stream * 2, 1);
    }
    const auto total_stride = std::accumulate(strides.begin(), strides.end(), std::uint64_t{});
    // The skinned layout can record a different section stride. The stream declaration
    // supplies the stored buffer strides, which include the blend streams.
    if ((!skinned && total_stride != integer(section, 0x1e, 1)) ||
        !fits(vertices, vertex_offset, total_stride * vertex_count)) {
        return core::Status::Error("Invalid MeshSet vertex stride or buffer range.");
    }

    std::size_t position = 0;
    while (position < element_count && integer(declaration, position * 4, 1) != 1) {
        ++position;
    }
    if (position == element_count) {
        return core::Status::Error("MeshSet section has no position element.");
    }
    const auto format = integer(declaration, position * 4 + 1, 1);
    const auto offset = integer(declaration, position * 4 + 2, 1);
    const auto stream = integer(declaration, position * 4 + 3, 1);
    const unsigned size = format == 3 ? 12 : format == 4 ? 16 : format == 8 ? 8 : 0;
    if (size == 0 || stream >= stream_count || offset + size > strides[stream]) {
        return core::Status::Error("Unsupported or invalid MeshSet position declaration.");
    }
    const auto stream_offset = vertex_offset +
        std::accumulate(strides.begin(), strides.begin() + stream, std::uint64_t{}) * vertex_count;
    const bool half = format == 8;
    const unsigned component_size = half ? 2 : 4;
    mesh.positions.reserve(static_cast<std::size_t>(vertex_count));
    for (std::uint64_t i = 0; i < vertex_count; ++i) {
        if (stop.stop_requested()) {
            return core::Status::Error("Mesh decode cancelled.");
        }
        const auto at = stream_offset + i * strides[stream] + offset;
        const std::array xyz{position_component(vertices, at, half),
                            position_component(vertices, at + component_size, half),
                            position_component(vertices, at + 2 * component_size, half)};
        if (!std::isfinite(xyz[0]) || !std::isfinite(xyz[1]) || !std::isfinite(xyz[2])) {
            return core::Status::Error("Non-finite MeshSet vertex position.");
        }
        mesh.positions.push_back(xyz);
    }
    mesh.indices.reserve(static_cast<std::size_t>(index_count));
    for (std::uint64_t i = 0; i < index_count; ++i) {
        if (stop.stop_requested()) {
            return core::Status::Error("Mesh decode cancelled.");
        }
        const auto index = integer(indices, index_offset + i * index_width, index_width);
        if (index >= vertex_count) {
            return core::Status::Error("MeshSet index exceeds section vertex count.");
        }
        mesh.indices.push_back(static_cast<std::uint32_t>(index));
    }
    return mesh;
}

}  // namespace

core::Result<MeshLod> read_mesh_lod(
    const FrostbiteAssetManager& manager, const ExtractedAsset& asset,
    std::size_t lod_index, std::stop_token stop) {
    const std::span<const char> resource = asset.bytes;
    if (asset.resource_type != mesh_set_resource_type || resource.size() < header_size) {
        return core::Status::Error("Expected a MeshSet resource.");
    }
    const auto mesh_type = integer(resource, 0x7c, 1);
    const bool skinned = mesh_type == 1;
    const auto mesh_header_size = skinned ? skinned_header_size : header_size;
    const auto mesh_lod_size = skinned ? skinned_lod_size : lod_size;
    if (mesh_type > 1 || resource.size() < mesh_header_size ||
        integer(resource, 0, 4) != mesh_header_size - 16 || integer(resource, 4, 4) != mesh_lod_size ||
        integer(resource, 8, 4) != section_size) {
        return core::Status::Error("Unsupported MeshSet layout.");
    }
    const auto lod_count = integer(resource, 0xb4, 2);
    if (lod_count > 7 || lod_index >= lod_count) {
        return core::Status::Error("Invalid MeshSet LOD count or selection.");
    }
    const auto lod_offset = relocated(resource, 0x30 + 8 * lod_index);
    if (lod_offset < mesh_header_size || !fits(resource, lod_offset, mesh_lod_size)) {
        return core::Status::Error("Invalid MeshSet LOD offset.");
    }
    const auto lod = resource.subspan(lod_offset, mesh_lod_size);
    const auto section_count = integer(lod, 8, 4);
    const auto sections_offset = relocated(resource, lod_offset + 0x0c);
    if (sections_offset < lod_offset + mesh_lod_size ||
        !fits(resource, sections_offset, section_count * section_size)) {
        return core::Status::Error("Invalid MeshSet section range.");
    }
    const auto index_format = integer(lod, 0x54, 4);
    const unsigned index_width = index_format == 0x21 ? 2 : index_format == 0x2e ? 4 : 0;
    const auto index_bytes = integer(lod, 0x58, 4);
    const auto vertex_bytes = integer(lod, 0x5c, 4);
    if (index_width == 0 || index_bytes % index_width != 0) {
        return core::Status::Error("Unsupported or invalid MeshSet index buffer.");
    }
    io::Guid guid;
    std::memcpy(guid.bytes.data(), lod.data() + 0x74, guid.bytes.size());
    if (guid.bytes == io::Guid{}.bytes) {
        return core::Status::Error("MeshSet inline geometry is unsupported.");
    }
    if (stop.stop_requested()) {
        return core::Status::Error("Mesh decode cancelled.");
    }
    const auto chunk = manager.read_chunk(guid);
    if (!chunk) {
        return chunk.status();
    }
    const std::span<const char> geometry = chunk.value().bytes;
    if (!fits(geometry, vertex_bytes, index_bytes)) {
        return core::Status::Error("Truncated MeshSet geometry chunk.");
    }
    MeshLod result{static_cast<std::size_t>(lod_count), {}, {}, {}};
    for (std::size_t axis = 0; axis < 3; ++axis) {
        result.bounds_min[axis] = position_component(resource, 0x10 + 4 * axis, false);
        result.bounds_max[axis] = position_component(resource, 0x20 + 4 * axis, false);
        if (!std::isfinite(result.bounds_min[axis]) || !std::isfinite(result.bounds_max[axis]) ||
            result.bounds_min[axis] > result.bounds_max[axis]) {
            return core::Status::Error("Invalid MeshSet bounds.");
        }
    }
    const auto vertices = geometry.first(vertex_bytes);
    const auto indices = geometry.subspan(vertex_bytes, index_bytes);
    for (std::size_t i = 0; i < section_count; ++i) {
        const auto record = resource.subspan(sections_offset + i * section_size, section_size);
        auto section = decode_section(resource, record, vertices, indices, index_width, skinned, stop);
        if (!section) {
            return core::Status::Error("MeshSet section " + std::to_string(i) + ": " + section.status().message);
        }
        result.sections.push_back(std::move(section.value()));
    }
    return result;
}

}  // namespace reskate::sdk
