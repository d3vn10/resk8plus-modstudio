#pragma once

#include "reskate/sdk/sdk.hpp"

namespace reskate::sdk {

/// Return the current installation's cached detail, if its inputs still match.
[[nodiscard]] std::optional<AssetIndexDetail> cached_asset_detail(
    const std::filesystem::path& root, bool include_patch);

/// Reuse a matching snapshot or scan the game and publish a replacement.
[[nodiscard]] core::Result<AssetIndex> load_asset_index(
    const std::filesystem::path& root, bool include_patch,
    AssetIndexDetail detail = AssetIndexDetail::MetadataOnly, std::stop_token stop = {});

[[nodiscard]] core::Result<std::vector<std::string>> cached_game_builds();
[[nodiscard]] core::Status clear_asset_cache();

}  // namespace reskate::sdk
