#pragma once

#include "reskate/core/status.hpp"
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
};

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
