#pragma once

#include "reskate/core/status.hpp"
#include "reskate/sdk/initfs.hpp"
#include "reskate/sdk/sdk.hpp"

#include <filesystem>
#include <string>

namespace reskate::modding {

class CosmeticService {
public:
    core::Status scan(const sdk::FrostbiteAssetManager& assets);
};

class ModCompiler {
public:
    core::Status build(const std::filesystem::path& staging_root);
    // Adds a rebuilt InitFS to an existing, separate staging root.
    core::Status stage_initfs(const std::filesystem::path& game_root,
                              const std::filesystem::path& staging_root,
                              std::span<const sdk::InitFsReplacement> replacements);
};

core::Status export_initfs(const std::filesystem::path& game_root,
                           const std::filesystem::path& destination,
                           std::span<const sdk::InitFsReplacement> replacements);

class MapCompiler {
public:
    core::Status compile(const std::filesystem::path& scene_path,
                         const std::filesystem::path& staging_root);
};

class PatchDeployer {
public:
    core::Status deploy(const std::filesystem::path& game_root,
                        const std::filesystem::path& staging_root,
                        const std::string& mod_folder);
};

}  // namespace reskate::modding
