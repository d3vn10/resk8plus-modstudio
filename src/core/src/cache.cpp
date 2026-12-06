#include "reskate/core/cache.hpp"

#include <cstdlib>
#include <system_error>

namespace reskate::core {

CacheManager::CacheManager(std::filesystem::path root)
    : root_(root.empty() ? default_cache_root() : std::move(root)) {}

std::filesystem::path CacheManager::default_cache_root() {
    if (const char* local_app_data = std::getenv("LOCALAPPDATA"); local_app_data && *local_app_data) {
        return std::filesystem::path(local_app_data) / "ReSkateStudio" / "Cache";
    }
    std::error_code ec;
    auto tmp = std::filesystem::temp_directory_path(ec);
    if (!ec && !tmp.empty()) {
        return tmp / "ReSkateStudio" / "Cache";
    }
    return std::filesystem::path("ReSkateStudioCache");
}

Status CacheManager::ensure_ready() const {
    std::error_code ec;
    std::filesystem::create_directories(root_, ec);
    if (ec) {
        return Status::Error("failed to create cache directory: " + ec.message());
    }
    return Status::Ok();
}

Result<std::filesystem::path> CacheManager::resolve(std::string_view relative_name) const {
    if (relative_name.empty()) {
        return Status::Error("cache path cannot be empty");
    }
    std::filesystem::path rel(relative_name);
    if (rel.is_absolute()) {
        return Status::Error("cache path must be relative");
    }
    for (const auto& part : rel) {
        if (part == "..") {
            return Status::Error("cache path cannot traverse parent directories");
        }
    }
    return root_ / rel;
}

}  // namespace reskate::core
