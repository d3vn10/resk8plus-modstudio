#include "reskate/studio/asset_browser.hpp"

#include <algorithm>

namespace reskate::studio {
namespace {

char fold_ascii(char character) {
    if (character >= 'A' && character <= 'Z') {
        return static_cast<char>(character + ('a' - 'A'));
    }
    return character;
}

bool equal_folded(char left, char right) {
    return fold_ascii(left) == fold_ascii(right);
}

}  // namespace

AssetFolder build_asset_tree(
    std::span<const AssetBrowserEntry> entries, const AssetBrowserFilter& filter) {
    auto query = filter.search;
    const bool search_type = filter.type_search_prefix && query.starts_with('*');
    if (search_type) {
        query.remove_prefix(1);
    }

    std::vector<std::size_t> matches;
    for (std::size_t index = 0; index < entries.size(); ++index) {
        const auto& entry = entries[index];
        if ((filter.kind && *filter.kind != entry.kind) ||
            (filter.edited_only && !entry.edited) ||
            (!filter.type.empty() && !std::ranges::equal(entry.type, filter.type, equal_folded))) {
            continue;
        }
        const auto field = search_type ? entry.type : entry.name;
        if (query.empty() || !std::ranges::search(field, query, equal_folded).empty()) {
            matches.push_back(index);
        }
    }
    std::stable_sort(matches.begin(), matches.end(), [entries](auto left, auto right) {
        return entries[left].name < entries[right].name;
    });

    AssetFolder root;
    for (const auto index : matches) {
        auto* folder = &root;
        ++folder->asset_count;
        auto path = entries[index].name;
        for (auto slash = path.find('/'); slash != std::string_view::npos; slash = path.find('/')) {
            const auto component = path.substr(0, slash);
            path.remove_prefix(slash + 1);
            if (!component.empty() && !path.empty()) {
                auto child = folder->folders.lower_bound(component);
                if (child == folder->folders.end() || child->first != component) {
                    child = folder->folders.emplace_hint(child, std::string(component), AssetFolder{});
                }
                folder = &child->second;
                ++folder->asset_count;
            }
        }
        folder->assets.push_back(index);
    }
    return root;
}

}  // namespace reskate::studio
