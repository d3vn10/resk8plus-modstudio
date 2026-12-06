#pragma once

#include "reskate/core/status.hpp"

#include <filesystem>
#include <string_view>

namespace reskate::core {

/// Manages `%LOCALAPPDATA%\ReSkateStudio\Cache\` and derived cache paths.
class CacheManager {
public:
    explicit CacheManager(std::filesystem::path root = {});

    /// Returns the resolved cache root directory.
    [[nodiscard]] const std::filesystem::path& root() const noexcept { return root_; }

    /// Ensures the cache root directory exists on disk.
    [[nodiscard]] Status ensure_ready() const;

    /// Resolves a relative filename inside the cache root, rejecting path traversal.
    [[nodiscard]] Result<std::filesystem::path> resolve(std::string_view relative_name) const;

    /// Returns the default cache root (`%LOCALAPPDATA%\ReSkateStudio\Cache`).
    [[nodiscard]] static std::filesystem::path default_cache_root();

private:
    std::filesystem::path root_;
};

}  // namespace reskate::core
