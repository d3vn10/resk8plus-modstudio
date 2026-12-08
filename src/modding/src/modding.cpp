#include "reskate/modding/modding.hpp"

#include <windows.h>

#include <fstream>

namespace reskate::modding {
namespace {

core::Status write_initfs(const std::filesystem::path& destination,
                          const std::vector<std::uint8_t>& archive) {
    wchar_t temporary[MAX_PATH]{};
    if (!GetTempFileNameW(destination.parent_path().c_str(), L"rsi", 0, temporary)) {
        return core::Status::Error("Could not create a temporary InitFS file.");
    }
    std::ofstream output(std::filesystem::path(temporary), std::ios::binary);
    output.write(reinterpret_cast<const char*>(archive.data()),
                 static_cast<std::streamsize>(archive.size()));
    output.close();
    if (!output || !MoveFileExW(temporary, destination.c_str(), MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(temporary);
        return core::Status::Error("Could not save InitFS. Choose a new output file in a writable directory.");
    }
    return core::Status::Ok();
}

bool is_unlinked_directory(const std::filesystem::path& path) {
    const auto attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES &&
           (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0 &&
           (attributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0;
}

}  // namespace

core::Status export_initfs(const std::filesystem::path& game_root,
                           const std::filesystem::path& destination,
                           std::span<const sdk::InitFsReplacement> replacements) {
    const auto archive = sdk::replace_game_initfs_entries(game_root, replacements);
    if (!archive) {
        return archive.status();
    }
    return write_initfs(std::filesystem::absolute(destination), archive.value());
}

core::Status ModCompiler::stage_initfs(const std::filesystem::path& game_root,
                                       const std::filesystem::path& staging_root,
                                       std::span<const sdk::InitFsReplacement> replacements) {
    std::error_code error;
    const auto stage = std::filesystem::canonical(staging_root, error);
    if (error || !is_unlinked_directory(stage)) {
        return core::Status::Error("Choose an existing staging directory.");
    }
    if (std::filesystem::equivalent(game_root, stage, error) || error) {
        return core::Status::Error("Choose a staging directory separate from the game installation.");
    }
    const auto archive = sdk::replace_game_initfs_entries(game_root, replacements);
    if (!archive) {
        return archive.status();
    }
    const auto patch = stage / "Patch";
    std::filesystem::create_directory(patch, error);
    if (error || !is_unlinked_directory(patch)) {
        return core::Status::Error("Staged Patch must be a writable directory without a link.");
    }
    return write_initfs(patch / "initfs_win32", archive.value());
}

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

}  // namespace reskate::modding
