#pragma once

#include "reskate/core/status.hpp"

#include <cstddef>
#include <cstdint>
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

/// Reads the first instance type name when embedded named reflection is available.
[[nodiscard]] std::string read_ebx_root_type(std::span<const char> bytes);

/// Formats embedded reflection and instance values for read-only inspection.
core::Result<std::string> describe_ebx_properties(std::span<const char> bytes);

}  // namespace reskate::sdk
