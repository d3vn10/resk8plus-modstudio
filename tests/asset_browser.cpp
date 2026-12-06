#include "reskate/studio/asset_browser.hpp"

#include <array>
#include <iostream>

int main() {
    using namespace reskate::studio;
    const std::array entries{
        AssetBrowserEntry{"items/board/zebra", "TextureAsset", AssetKind::Ebx, true},
        AssetBrowserEntry{"items/board/alpha", "TextureAsset"},
        AssetBrowserEntry{"items/board/alpha", "TextureResource", AssetKind::Resource, true},
        AssetBrowserEntry{"items/shoes/alpha", "MeshAsset", AssetKind::Ebx, true},
        AssetBrowserEntry{"loose-chunk", "", AssetKind::Chunk}
    };

    const auto tree = build_asset_tree(entries);
    if (tree.asset_count != 5 || tree.assets != std::vector<std::size_t>{4} ||
        tree.folders.at("items").asset_count != 4 ||
        tree.folders.at("items").folders.at("board").assets != std::vector<std::size_t>{1, 2, 0}) {
        std::cerr << "Incorrect folder counts or asset order\n";
        return 1;
    }

    const auto filtered = build_asset_tree(entries, {"*TEXTURE", "textureasset", AssetKind::Ebx, true});
    if (filtered.asset_count != 1 || filtered.folders.at("items").folders.size() != 1 ||
        filtered.folders.at("items").folders.at("board").assets != std::vector<std::size_t>{0}) {
        std::cerr << "Combined filters failed to select the edited texture\n";
        return 1;
    }

    if (build_asset_tree(entries, {"BOARD/ALPHA"}).asset_count != 2 ||
        build_asset_tree(entries, {"zebra", "", AssetKind::Chunk}).asset_count != 0) {
        std::cerr << "Name or kind filter failed\n";
        return 1;
    }
}
