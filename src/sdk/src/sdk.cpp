#include "reskate/sdk/sdk.hpp"

#include <system_error>

namespace reskate::sdk {

BuildProfile detect_build_profile(const std::filesystem::path& game_root) {
    BuildProfile profile;
    std::error_code ec;
    if (!game_root.empty() && std::filesystem::exists(game_root / "Data" / "layout.toc", ec)) {
        profile.layout_kind = BuildLayoutKind::PersistentCatalog;
    }
    return profile;
}

core::Status FrostbiteAssetManager::load(const std::filesystem::path& game_root, bool /*include_patch*/) {
    std::error_code ec;
    if (game_root.empty() || !std::filesystem::exists(game_root, ec)) {
        return core::Status::Error("game root does not exist");
    }
    profile_ = detect_build_profile(game_root);
    return core::Status::Error("FrostbiteAssetManager::load not yet implemented (Phase 2)");
}

}  // namespace reskate::sdk
