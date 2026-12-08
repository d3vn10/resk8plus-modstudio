#pragma once

#include "reskate/core/status.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <vector>

namespace reskate::modding {

using EditBytes = std::shared_ptr<const std::vector<char>>;

enum class ProjectResourceKind : std::uint32_t { Ebx = 1, Res = 2, Chunk = 3 };

struct ProjectEdit {
    EditBytes bytes;
    std::vector<std::string> bundles;
    bool added = false;
    std::string user_data;
    std::vector<std::string> superbundles;
    std::vector<std::string> links;
    std::uint32_t res_type = 0;
    std::uint64_t res_id = 0;
    std::vector<char> res_metadata;
    // Shared wire fields for the chunk GUID and range metadata.
    std::array<char, 36> chunk_metadata{};
    std::uint32_t first_mip = 0xffffffff;
};

struct EbxProject {
    std::uint32_t head = 0;
    std::string title;
    std::string author;
    std::string category;
    std::string version = "1.0";
    std::string description;
    std::map<std::string, ProjectEdit, std::less<>> edits;
    std::map<std::pair<ProjectResourceKind, std::string>, ProjectEdit> other_resources;
    std::map<std::string, std::vector<std::uint8_t>, std::less<>> initfs_edits;
};

core::Result<EbxProject> read_ebx_project(const std::filesystem::path& path);
core::Status write_ebx_project(const std::filesystem::path& path, const EbxProject& project);
core::Status export_ebx_fbmod(const std::filesystem::path& path,
                             const std::filesystem::path& game_root, const EbxProject& project);

enum class ModOverlapResolution { Identical, LoadOrder };

struct ModOverlap {
    ProjectResourceKind kind;
    std::string name;
    std::vector<std::size_t> mod_indices;
    bool same_payload;
    // Exact resource metadata comparison in serialized order, excluding the payload digest.
    bool same_metadata;

    ModOverlapResolution default_resolution() const {
        return same_payload && same_metadata ? ModOverlapResolution::Identical
                                             : ModOverlapResolution::LoadOrder;
    }

    // Owners are in input order. The last enabled mod has highest priority.
    std::size_t winning_mod_index() const { return mod_indices.back(); }
};

// Reports shared resource targets in Studio-style Frosty v6 exports.
core::Result<std::vector<ModOverlap>> find_mod_overlaps(
    const std::vector<std::filesystem::path>& paths);

}  // namespace reskate::modding
