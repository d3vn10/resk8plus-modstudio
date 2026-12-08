#pragma once

#include "reskate/core/status.hpp"
#include "reskate/sdk/sdk.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace reskate::sdk {

struct EbxChunk {
    std::string tag;
    std::size_t offset;
    std::uint32_t size;
};

/// Reads chunk descriptors in file order. Offsets point to the payload.
core::Result<std::vector<EbxChunk>> inspect_ebx(std::span<const char> bytes);

/// Returns the partition GUID as a view into the supplied EBX bytes.
[[nodiscard]] core::Result<std::span<const char, 16>> read_ebx_partition_guid(std::span<const char> bytes);

/// Reads the first instance type name when embedded named reflection is available.
[[nodiscard]] std::string read_ebx_root_type(std::span<const char> bytes);

/// Reads the ResourceRef field inherited by a texture EBX's root instance.
[[nodiscard]] std::optional<std::uint64_t> read_ebx_texture_resource(std::span<const char> bytes);
[[nodiscard]] std::optional<std::uint64_t> read_ebx_mesh_resource(std::span<const char> bytes);

/// Reads chunk GUIDs from a reflected NewWaveAsset or LocalizedWaveAsset root.
core::Result<std::vector<io::Guid>> read_ebx_audio_chunks(std::span<const char> bytes);

/// Formats embedded reflection and instance values for read-only inspection.
core::Result<std::string> describe_ebx_properties(std::span<const char> bytes);

}  // namespace reskate::sdk
