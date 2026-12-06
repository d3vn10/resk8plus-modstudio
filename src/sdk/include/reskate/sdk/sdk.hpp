#pragma once

#include "reskate/core/status.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>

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

/// Build compatibility profile selected via non-blocking fingerprinting.
struct BuildProfile {
    std::string build_id = "default";
    BuildLayoutKind layout_kind = BuildLayoutKind::AutoDetect;
};

/// Selects a compatibility profile for `game_root`. Never blocks valid data on hash mismatch.
BuildProfile detect_build_profile(const std::filesystem::path& game_root);

/// Frostbite asset index and archive access facade (Phase 2).
class FrostbiteAssetManager {
public:
    core::Status load(const std::filesystem::path& game_root, bool include_patch = true);
    [[nodiscard]] const BuildProfile& profile() const noexcept { return profile_; }

private:
    BuildProfile profile_;
};

}  // namespace reskate::sdk
