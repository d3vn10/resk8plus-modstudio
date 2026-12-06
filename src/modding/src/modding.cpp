#include "reskate/modding/modding.hpp"

namespace reskate::modding {

core::Status CosmeticService::scan(const sdk::FrostbiteAssetManager& /*assets*/) {
    return core::Status::Error("CosmeticService::scan not yet implemented (Phase 5)");
}

core::Status ModCompiler::build(const std::filesystem::path& /*staging_root*/) {
    return core::Status::Error("ModCompiler::build not yet implemented (Phase 6)");
}

core::Status MapCompiler::compile(const std::filesystem::path& /*scene_path*/,
                                  const std::filesystem::path& /*staging_root*/) {
    return core::Status::Error("MapCompiler::compile not yet implemented (Phase 7)");
}

core::Status PatchDeployer::deploy(const std::filesystem::path& /*game_root*/,
                                   const std::filesystem::path& /*staging_root*/,
                                   const std::string& /*mod_folder*/) {
    return core::Status::Error("PatchDeployer::deploy not yet implemented (Phase 6)");
}

}  // namespace reskate::modding
