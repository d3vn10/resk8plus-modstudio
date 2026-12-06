#include "reskate/sdk/sdk.hpp"

namespace reskate::sdk {

BuildProfile detect_build_profile(const std::filesystem::path& game_root) {
    BuildProfile profile;
    if (const auto layout = read_game_layout(game_root, false)) {
        profile.layout_kind = layout.value().base.layout_kind;
    }
    return profile;
}

core::Status FrostbiteAssetManager::load(const std::filesystem::path& game_root, bool include_patch) {
    auto layout = read_game_layout(game_root, include_patch);
    if (!layout) {
        return layout.status();
    }
    auto tocs = read_game_tocs(game_root, layout.value());
    if (!tocs) {
        return tocs.status();
    }
    profile_.layout_kind = layout.value().layout_kind();
    game_root_ = game_root;
    layout_ = std::move(layout).value();
    tocs_ = std::move(tocs).value();
    return core::Status::Ok();
}

}  // namespace reskate::sdk
