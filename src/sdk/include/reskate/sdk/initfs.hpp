#pragma once

#include "reskate/core/status.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace reskate::sdk {

using InitFsKey = std::array<std::uint8_t, 16>;
inline constexpr std::size_t max_initfs_archive_size = 64 * 1024 * 1024;

struct InitFsEntry {
    std::string name;
    std::vector<std::uint8_t> payload;
};

struct InitFsReplacement {
    std::string_view name;
    std::span<const std::uint8_t> payload;
};

/// Rebuild once with all edits. Names must be distinct and present in the archive.
core::Result<std::vector<std::uint8_t>> replace_initfs_entries(
    const std::filesystem::path& archive, const InitFsKey& key,
    std::span<const InitFsReplacement> replacements);

/// Apply all edits to Data/initfs_win32 using the installed executable's key profile.
core::Result<std::vector<std::uint8_t>> replace_game_initfs_entries(
    const std::filesystem::path& game_root, std::span<const InitFsReplacement> replacements);

/// Read a single InitFS archive. Entry names are archive paths and are never written to disk.
core::Result<std::vector<InitFsEntry>> read_initfs(const std::filesystem::path& archive,
                                                 const InitFsKey& key);

/// Read Data/initfs_win32 using the installed executable for encrypted archives.
core::Result<std::vector<InitFsEntry>> read_game_initfs(const std::filesystem::path& game_root);

/// Build an edited copy of an archive, preserving its native header and encryption mode.
/// The replacement targets one existing entry by exact archive name. No files are written.
core::Result<std::vector<std::uint8_t>> replace_initfs_entry(
    const std::filesystem::path& archive, const InitFsKey& key, std::string_view name,
    std::span<const std::uint8_t> payload);

/// Build an edited copy of Data/initfs_win32 using the installed executable's key profile.
core::Result<std::vector<std::uint8_t>> replace_game_initfs_entry(
    const std::filesystem::path& game_root, std::string_view name,
    std::span<const std::uint8_t> payload);

}  // namespace reskate::sdk
