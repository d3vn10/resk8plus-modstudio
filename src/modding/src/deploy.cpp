#include "reskate/modding/modding.hpp"

#include <windows.h>

#include <algorithm>
#include <string_view>
#include <system_error>

namespace reskate::modding {
namespace {

namespace fs = std::filesystem;

bool valid_mod_folder(std::string_view name) {
    if (name.empty() || name.size() > 64 || name.front() == '.' || name.front() == ' ' ||
        name.back() == '.' || name.back() == ' ') {
        return false;
    }
    if (!std::ranges::all_of(name, [](char c) {
            return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                   (c >= '0' && c <= '9') || c == ' ' || c == '_' || c == '-' || c == '.';
        })) {
        return false;
    }
    std::string stem(name.substr(0, name.find('.')));
    stem.erase(stem.find_last_not_of(' ') + 1);
    std::ranges::transform(stem, stem.begin(), [](char c) {
        return c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c;
    });
    return stem != "CON" && stem != "PRN" && stem != "AUX" && stem != "NUL" &&
           !(stem.size() == 4 && (stem.starts_with("COM") || stem.starts_with("LPT")) &&
             stem.back() >= '0' && stem.back() <= '9');
}

bool unlinked_directory_chain(const fs::path& path) {
    for (auto current = path; !current.empty(); current = current.parent_path()) {
        const auto attributes = GetFileAttributesW(current.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY) ||
            (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
            return false;
        }
        if (current == current.root_path()) {
            break;
        }
    }
    return true;
}

// Owns only a fresh, private directory created by this deployment.
struct PendingMod {
    fs::path directory;

    ~PendingMod() {
        if (!directory.empty()) {
            std::error_code error;
            fs::remove_all(directory, error);
        }
    }
};

core::Status copy_patch(const fs::path& patch, const fs::path& pending) {
    for (const auto& entry : fs::recursive_directory_iterator(patch)) {
        const auto attributes = GetFileAttributesW(entry.path().c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES ||
            (attributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DEVICE))) {
            return core::Status::Error("Staged Patch contains a link or an unreadable entry.");
        }
        const auto destination = pending / entry.path().lexically_relative(patch);
        if (attributes & FILE_ATTRIBUTE_DIRECTORY) {
            fs::create_directory(destination);
        } else {
            fs::copy_file(entry.path(), destination);
        }
    }
    return core::Status::Ok();
}

}  // namespace

core::Status PatchDeployer::deploy(const fs::path& game_root, const fs::path& staging_root,
                                   const std::string& mod_folder) {
    if (!valid_mod_folder(mod_folder)) {
        return core::Status::Error("Choose a valid mod folder name of 1 to 64 characters.");
    }
    try {
        const auto game = fs::absolute(game_root);
        const auto stage = fs::absolute(staging_root);
        const auto patch = stage / "Patch";
        if (!unlinked_directory_chain(game) || !unlinked_directory_chain(patch) ||
            fs::equivalent(game, stage)) {
            return core::Status::Error("Choose an unlinked installation and a separate staged Patch.");
        }
        const auto layout = patch / "layout.toc";
        const auto attributes = GetFileAttributesW(layout.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES ||
            (attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) ||
            fs::file_size(layout) == 0) {
            return core::Status::Error("The staged Patch needs a regular, nonempty layout.toc.");
        }
        for (auto parent = game; parent != parent.root_path(); parent = parent.parent_path()) {
            if (fs::equivalent(parent, patch)) {
                return core::Status::Error("Keep the installation outside the staged Patch.");
            }
        }
        const auto mods = game / "Mods";
        fs::create_directory(mods);
        if (!unlinked_directory_chain(mods)) {
            return core::Status::Error("Mods must be a directory without links.");
        }
        for (auto parent = patch; parent != parent.root_path(); parent = parent.parent_path()) {
            if (fs::equivalent(parent, mods)) {
                return core::Status::Error("Keep the staged Patch outside Mods.");
            }
        }
        const auto destination = mods / mod_folder;
        if (GetFileAttributesW(destination.c_str()) != INVALID_FILE_ATTRIBUTES) {
            return core::Status::Error("A mod with that name already exists.");
        }

        // Copy beside Mods so the launcher cannot discover an incomplete package.
        const auto pending_path = game / (".reskate-studio-staging-" +
            std::to_string(GetCurrentProcessId()) + "-" + std::to_string(GetTickCount64()));
        if (!fs::create_directory(pending_path)) {
            return core::Status::Error("Could not reserve the deployment staging directory.");
        }
        PendingMod pending{pending_path};
        const auto copied = copy_patch(patch, pending.directory);
        if (!copied) {
            return copied;
        }
        if (!MoveFileExW(pending.directory.c_str(), destination.c_str(), MOVEFILE_WRITE_THROUGH)) {
            return core::Status::Error("Could not publish the new mod (Windows error " +
                                       std::to_string(GetLastError()) + ").");
        }
        pending.directory.clear();
        return core::Status::Ok();
    } catch (const fs::filesystem_error& error) {
        return core::Status::Error(error.what());
    }
}

}  // namespace reskate::modding
