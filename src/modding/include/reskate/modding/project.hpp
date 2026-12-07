#pragma once

#include "reskate/core/status.hpp"

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <span>
#include <vector>

namespace reskate::modding {

using EditBytes = std::shared_ptr<const std::vector<char>>;

struct ProjectEdit {
    EditBytes bytes;
    std::vector<std::string> bundles;
};

struct EbxProject {
    std::uint32_t head = 0;
    std::string title;
    std::string author;
    std::string category;
    std::string version = "1.0";
    std::string description;
    std::map<std::string, ProjectEdit, std::less<>> edits;
};

// Validates the payload requirements shared by EBX import and project save.
core::Status validate_ebx_replacement(std::span<const char> bytes);
core::Result<EbxProject> read_ebx_project(const std::filesystem::path& path);
core::Status write_ebx_project(const std::filesystem::path& path, const EbxProject& project);

}  // namespace reskate::modding
