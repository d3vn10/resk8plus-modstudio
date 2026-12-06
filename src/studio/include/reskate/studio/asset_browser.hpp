#pragma once

#include <cstddef>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace reskate::studio {

enum class AssetKind { Ebx, Resource, Chunk };

struct AssetBrowserEntry {
    std::string_view name;
    std::string_view type;
    AssetKind kind = AssetKind::Ebx;
    bool edited = false;
};

struct AssetBrowserFilter {
    std::string_view search;  // Leading '*' searches the type instead of the name.
    std::string_view type;    // Exact type match when set.
    std::optional<AssetKind> kind;
    bool edited_only = false;
    bool type_search_prefix = true;
};

struct AssetFolder {
    std::map<std::string, AssetFolder, std::less<>> folders;
    std::vector<std::size_t> assets;  // Indices in the input span, ordered by name.
    std::size_t asset_count = 0;    // Includes all descendant folders.
};

/// Build the filtered tree. The returned tree owns its folder names.
[[nodiscard]] AssetFolder build_asset_tree(
    std::span<const AssetBrowserEntry> entries, const AssetBrowserFilter& filter = {});

}  // namespace reskate::studio
