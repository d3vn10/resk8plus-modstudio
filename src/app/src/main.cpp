#include "reskate/core/cli.hpp"
#include "reskate/modding/modding.hpp"
#include "reskate/modding/project.hpp"
#include "reskate/sdk/asset_cache.hpp"
#include "reskate/sdk/ebx.hpp"
#include "reskate/sdk/initfs.hpp"
#include "reskate/sdk/mesh.hpp"
#include "reskate/sdk/sdk.hpp"
#include "reskate/studio/workspace.hpp"

#include <windows.h>
#include <shellapi.h>

#include <algorithm>
#include <charconv>
#include <exception>
#include <fstream>
#include <memory>
#include <set>
#include <sstream>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

int mod_overlaps(const std::vector<std::string_view>& args, std::ostream& out, std::ostream& err) {
    std::span<const std::string_view> inputs(args);
    const bool show_resolution = !inputs.empty() && inputs.front() == "--show-resolution";
    if (show_resolution) {
        inputs = inputs.subspan(1);
    }
    if (inputs.size() < 2) {
        err << "usage: ReSkateStudio mod-overlaps [--show-resolution] <first.fbmod> <second.fbmod> [more.fbmod ...]\n";
        return 2;
    }
    std::vector<std::filesystem::path> paths;
    for (const auto arg : inputs) {
        paths.emplace_back(std::u8string(arg.begin(), arg.end()));
    }
    const auto overlaps = reskate::modding::find_mod_overlaps(paths);
    if (!overlaps) {
        err << "error: " << overlaps.status().message << '\n';
        return 1;
    }
    constexpr std::string_view kinds[] = {"", "EBX", "RES", "Chunk"};
    out << "overlaps=" << overlaps.value().size() << '\n';
    for (const auto& overlap : overlaps.value()) {
        out << kinds[static_cast<unsigned>(overlap.kind)] << '\t' << overlap.name;
        for (const auto index : overlap.mod_indices) {
            out << '\t' << inputs[index];
        }
        out << '\t' << (overlap.same_payload ? "payload=identical" : "payload=different")
            << '\t' << (overlap.same_metadata ? "metadata=identical" : "metadata=different");
        if (show_resolution) {
            const bool identical = overlap.default_resolution() == reskate::modding::ModOverlapResolution::Identical;
            out << '\t' << (identical ? "resolution=identical" : "resolution=load-order")
                << '\t' << "winner=" << inputs[overlap.winning_mod_index()];
        }
        out << '\n';
    }
    return 0;
}

int export_fbmod(const std::vector<std::string_view>& args, std::ostream& out, std::ostream& err) {
    if (args.size() != 3) {
        err << "usage: ReSkateStudio export-fbmod <game-root> <input.fbproject> <output.fbmod>\n";
        return 2;
    }
    const std::filesystem::path root(std::u8string(args[0].begin(), args[0].end()));
    const std::filesystem::path input(std::u8string(args[1].begin(), args[1].end()));
    const std::filesystem::path output(std::u8string(args[2].begin(), args[2].end()));
    std::error_code path_error;
    if (std::filesystem::equivalent(input, output, path_error)) {
        err << "error: Choose an output file different from the input project.\n";
        return 1;
    }
    const auto project = reskate::modding::read_ebx_project(input);
    if (!project) {
        err << "error: " << project.status().message << '\n';
        return 1;
    }
    const auto status = reskate::modding::export_ebx_fbmod(output, root, project.value());
    if (!status.ok) {
        err << "error: " << status.message << '\n';
        return 1;
    }
    out << "exported=" << args[2] << '\n';
    return 0;
}

int initfs_info(const std::vector<std::string_view>& args, std::ostream& out, std::ostream& err) {
    const bool list = args.size() == 2 && args.back() == "--list";
    if (args.size() != 1 && !list) {
        err << "usage: ReSkateStudio initfs-info <game-root> [--list]\n";
        return 2;
    }
    const auto root = std::filesystem::path(std::u8string(args[0].begin(), args[0].end()));
    const auto entries = reskate::sdk::read_game_initfs(root);
    if (!entries) {
        err << "error: " << entries.status().message << '\n';
        return 1;
    }
    std::uint64_t total_bytes = 0;
    for (const auto& entry : entries.value()) {
        total_bytes += entry.payload.size();
    }
    out << "files=" << entries.value().size() << '\n' << "bytes=" << total_bytes << '\n';
    if (list) {
        for (const auto& entry : entries.value()) {
            out << entry.payload.size() << '\t' << entry.name << '\n';
        }
    }
    return 0;
}

enum class InitFsEdit { Export, Stage, SaveProject };

template <InitFsEdit action>
int initfs_edit(const std::vector<std::string_view>& args, std::ostream& out, std::ostream& err) {
    constexpr bool export_archive = action == InitFsEdit::Export;
    if (args.size() < 4 || args.size() % 2 != 0) {
        if constexpr (action == InitFsEdit::SaveProject) {
            err << "usage: ReSkateStudio initfs-project-set <input.fbproject> <output.fbproject> <entry> <input> [<entry> <input> ...]\n";
        } else if constexpr (export_archive) {
            err << "usage: ReSkateStudio initfs-replace <game-root> <entry> <input> <output> [<entry> <input> ...]\n";
        } else {
            err << "usage: ReSkateStudio initfs-stage <game-root> <staging-root> <entry> <input> [<entry> <input> ...]\n";
        }
        return 2;
    }
    const std::filesystem::path root(std::u8string(args[0].begin(), args[0].end()));
    const auto target = args[export_archive ? 3 : 1];
    const std::filesystem::path destination(std::u8string(target.begin(), target.end()));
    std::vector<std::vector<std::uint8_t>> payloads;
    payloads.reserve((args.size() - 2) / 2);
    std::vector<reskate::sdk::InitFsReplacement> replacements;
    std::size_t available = reskate::sdk::max_initfs_archive_size;
    for (std::size_t entry = export_archive ? 1 : 2; entry < args.size(); entry += (entry == 1 ? 3 : 2)) {
        const auto path = args[entry + 1];
        const std::filesystem::path input_path(std::u8string(path.begin(), path.end()));
        std::ifstream input(input_path, std::ios::binary | std::ios::ate);
        const auto size = input.tellg();
        if (size < 0 || size > static_cast<std::streamoff>(available)) {
            err << "error: Cannot open the replacement file or total replacement size exceeds 64 MiB: "
                << path << '\n';
            return 1;
        }
        auto& payload = payloads.emplace_back(static_cast<std::size_t>(size));
        available -= payload.size();
        input.seekg(0);
        if (!input || (!payload.empty() &&
                       !input.read(reinterpret_cast<char*>(payload.data()), static_cast<std::streamsize>(size)))) {
            err << "error: Could not read the replacement file: " << path << '\n';
            return 1;
        }
        replacements.push_back({args[entry], payload});
    }
    if constexpr (action == InitFsEdit::SaveProject) {
        auto project = reskate::modding::read_ebx_project(root);
        if (!project) {
            err << "error: " << project.status().message << '\n';
            return 1;
        }
        std::set<std::string_view> names;
        for (std::size_t i = 0; i < replacements.size(); ++i) {
            const auto name = replacements[i].name;
            if (!names.insert(name).second) {
                err << "error: Duplicate InitFS replacement name: " << name << '\n';
                return 1;
            }
            project.value().initfs_edits.insert_or_assign(std::string(name), std::move(payloads[i]));
        }
        const auto status = reskate::modding::write_ebx_project(destination, project.value());
        if (!status) {
            err << "error: " << status.message << '\n';
            return 1;
        }
        out << "saved=" << target << '\n';
        return 0;
    }
    const auto status = export_archive ? reskate::modding::export_initfs(root, destination, replacements)
                                       : reskate::modding::ModCompiler{}.stage_initfs(root, destination, replacements);
    if (!status) {
        err << "error: " << status.message << '\n';
        return 1;
    }
    if constexpr (!export_archive) {
        out << "staged=" << target << "/Patch/initfs_win32\n";
    } else {
        out << "exported=" << target << '\n';
    }
    return 0;
}

int initfs_stage_project(const std::vector<std::string_view>& args, std::ostream& out, std::ostream& err) {
    if (args.size() != 3) {
        err << "usage: ReSkateStudio initfs-stage-project <game-root> <staging-root> <input.fbproject>\n";
        return 2;
    }
    const std::filesystem::path project_path(std::u8string(args[2].begin(), args[2].end()));
    const auto project = reskate::modding::read_ebx_project(project_path);
    if (!project) {
        err << "error: " << project.status().message << '\n';
        return 1;
    }
    if (project.value().initfs_edits.empty()) {
        err << "error: The project has no saved InitFS edits.\n";
        return 1;
    }
    std::vector<reskate::sdk::InitFsReplacement> replacements;
    for (const auto& [name, payload] : project.value().initfs_edits) {
        replacements.push_back({name, payload});
    }
    const std::filesystem::path game_root(std::u8string(args[0].begin(), args[0].end()));
    const std::filesystem::path staging_root(std::u8string(args[1].begin(), args[1].end()));
    const auto status = reskate::modding::ModCompiler{}.stage_initfs(game_root, staging_root, replacements);
    if (!status) {
        err << "error: " << status.message << '\n';
        return 1;
    }
    out << "staged=" << args[1] << "/Patch/initfs_win32\n";
    return 0;
}

int deploy_mod(const std::vector<std::string_view>& args, std::ostream& out, std::ostream& err) {
    if (args.size() != 3) {
        err << "usage: ReSkateStudio deploy-mod <game-root> <staging-root> <mod-folder>\n";
        return 2;
    }
    const std::filesystem::path game(std::u8string(args[0].begin(), args[0].end()));
    const std::filesystem::path stage(std::u8string(args[1].begin(), args[1].end()));
    const auto status = reskate::modding::PatchDeployer{}.deploy(game, stage, std::string(args[2]));
    if (!status) {
        err << "error: " << status.message << '\n';
        return 1;
    }
    out << "mod=Mods/" << args[2] << '\n';
    return 0;
}

std::filesystem::path installation_root(std::string_view arg) {
    const std::filesystem::path path(std::u8string(arg.begin(), arg.end()));
    if (_wcsicmp(path.filename().c_str(), L"Skate.exe") == 0 &&
        std::filesystem::is_regular_file(path)) {
        return std::filesystem::absolute(path).parent_path();
    }
    return path;
}

int index_assets(const std::vector<std::string_view>& args, std::ostream& out, std::ostream& err) {
    bool patch = false;
    bool types = false;
    bool valid = !args.empty();
    for (std::size_t i = 1; i < args.size(); ++i) {
        if (args[i] == "--patch" && !patch) {
            patch = true;
        } else if (args[i] == "--types" && !types) {
            types = true;
        } else {
            valid = false;
        }
    }
    if (!valid) {
        err << "usage: ReSkateStudio assets <game-root|Skate.exe> [--patch] [--types]\n";
        return 2;
    }
    using reskate::sdk::AssetIndexDetail;
    const auto assets = reskate::sdk::load_asset_index(installation_root(args[0]), patch,
        types ? AssetIndexDetail::EbxTypes : AssetIndexDetail::MetadataOnly);
    if (!assets) {
        err << "error: " << assets.status().message << '\n';
        return 1;
    }
    using reskate::sdk::AssetKind;
    const auto& index = assets.value();
    const auto count = [&](AssetKind kind) {
        return std::ranges::count(index.records, kind, &reskate::sdk::IndexedAsset::kind);
    };
    out << "superbundles=" << index.superbundle_count << '\n'
        << "bundles=" << index.bundle_count << '\n'
        << "ebx=" << count(AssetKind::Ebx) << '\n'
        << "resources=" << count(AssetKind::Resource) << '\n'
        << "chunks=" << count(AssetKind::Chunk) << '\n';
    return 0;
}

int asset_cache(const std::vector<std::string_view>& args, std::ostream& out, std::ostream& err) {
    if (args.size() == 1 && args[0] == "list") {
        const auto builds = reskate::sdk::cached_game_builds();
        if (!builds) {
            err << "error: " << builds.status().message << '\n';
            return 1;
        }
        for (const auto& hash : builds.value()) {
            out << "sha256=" << hash << '\n';
        }
        out << "builds=" << builds.value().size() << '\n';
        return 0;
    }
    if (args.size() == 1 && args[0] == "clear") {
        const auto status = reskate::sdk::clear_asset_cache();
        if (!status) {
            err << "error: " << status.message << '\n';
            return 1;
        }
        out << "cleared=1\n";
        return 0;
    }
    if ((args.size() == 2 || (args.size() == 3 && args[2] == "--patch")) && args[0] == "status") {
        const auto detail = reskate::sdk::cached_asset_detail(installation_root(args[1]), args.size() == 3);
        out << "cached=" << (detail ? 1 : 0) << '\n';
        if (detail) {
            out << "detail=" << (*detail == reskate::sdk::AssetIndexDetail::EbxTypes ? "types" : "metadata") << '\n';
        }
        return 0;
    }
    err << "usage: ReSkateStudio asset-cache list|clear|status <game-root|Skate.exe> [--patch]\n";
    return 2;
}

int find_name(const std::vector<std::string_view>& args, std::ostream& out, std::ostream& err) {
    if (args.size() < 2 || args.size() > 3) {
        err << "usage: ReSkateStudio find-name <game-root> <substring> [limit]\n";
        return 2;
    }
    std::uint64_t limit = 100;
    if (args.size() == 3) {
        const auto input = args[2];
        const auto end = input.data() + input.size();
        const auto [parsed, error] = std::from_chars(input.data(), end, limit);
        if (error != std::errc{} || parsed != end) {
            err << "error: invalid match limit\n";
            return 1;
        }
        limit = std::max<std::uint64_t>(1, limit);
    }

    const auto root = std::filesystem::path(std::u8string(args[0].begin(), args[0].end()));
    const auto assets = reskate::sdk::load_asset_index(root, false);
    if (!assets) {
        err << "error: " << assets.status().message << '\n';
        return 1;
    }

    using reskate::sdk::AssetKind;
    std::uint64_t matches = 0;
    for (const auto& asset : assets.value().records) {
        if (asset.kind == AssetKind::Chunk || asset.name.find(args[1]) == std::string::npos) {
            continue;
        }
        out << (asset.kind == AssetKind::Ebx ? "ebx " : "res ") << asset.name << '\n';
        if (++matches == limit) {
            break;
        }
    }
    out << "matches=" << matches << '\n';
    return 0;
}

int read_asset(const std::vector<std::string_view>& args, std::ostream& out, std::ostream& err,
               bool extract) {
    const auto required = extract ? 4u : 3u;
    const bool patch = args.size() == required + 1 && args.back() == "--patch";
    reskate::sdk::AssetKind kind;
    if (args.size() != required && !patch) {
        err << "usage: ReSkateStudio " << (extract ? "extract" : "read")
            << " <game-root> <ebx|res|chunk> <name>"
            << (extract ? " <output>" : "") << " [--patch]\n";
        return 2;
    }
    if (args[1] == "ebx") {
        kind = reskate::sdk::AssetKind::Ebx;
    } else if (args[1] == "res") {
        kind = reskate::sdk::AssetKind::Resource;
    } else if (args[1] == "chunk") {
        kind = reskate::sdk::AssetKind::Chunk;
    } else {
        err << "asset kind must be ebx, res, or chunk\n";
        return 2;
    }
    reskate::sdk::FrostbiteAssetManager manager;
    const auto status = manager.load(std::filesystem::path(std::u8string(args[0].begin(), args[0].end())), patch);
    if (!status) {
        err << "error: " << status.message << '\n';
        return 1;
    }
    const auto asset = manager.read_asset(kind, args[2]);
    if (!asset) {
        err << "error: " << asset.status().message << '\n';
        return 1;
    }
    const auto& [bytes, superbundle, bundle, encoded_size, resource_type] = asset.value();
    if (extract) {
        const auto path = std::filesystem::path(std::u8string(args[3].begin(), args[3].end()));
        std::ofstream output(path, std::ios::binary);
        output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        output.close();
        if (!output) {
            err << "error: could not write " << args[3] << '\n';
            return 1;
        }
    }
    out << "name=" << args[2] << '\n' << "superbundle=" << superbundle << '\n';
    if (!bundle.empty()) {
        out << "bundle=" << bundle << '\n';
    }
    out << "encoded=" << encoded_size << '\n' << "decoded=" << bytes.size() << '\n';
    return 0;
}

int inspect_ebx(const std::vector<std::string_view>& args, std::ostream& out, std::ostream& err,
                bool properties = false) {
    const bool patch = args.size() == 3 && args.back() == "--patch";
    if (!patch && (args.size() != 2 || args.back() == "--patch")) {
        err << "usage: ReSkateStudio " << (properties ? "ebx-values" : "ebx")
            << " <game-root> <asset> [--patch]\n";
        return 2;
    }
    reskate::sdk::FrostbiteAssetManager manager;
    const auto status = manager.load(std::filesystem::path(std::u8string(args[0].begin(), args[0].end())), patch);
    if (!status) {
        err << "error: " << status.message << '\n';
        return 1;
    }
    const auto asset = manager.read_asset(reskate::sdk::AssetKind::Ebx, args[1]);
    if (!asset) {
        err << "error: " << asset.status().message << '\n';
        return 1;
    }
    if (properties) {
        const auto description = reskate::sdk::describe_ebx_properties(asset.value().bytes);
        if (!description) {
            err << "error: " << description.status().message << '\n';
            return 1;
        }
        out << description.value();
        return 0;
    }
    const auto chunks = reskate::sdk::inspect_ebx(asset.value().bytes);
    if (!chunks) {
        err << "error: " << chunks.status().message << '\n';
        return 1;
    }
    out << "name=" << args[1] << '\n' << "decoded=" << asset.value().bytes.size() << '\n';
    for (const auto& [tag, offset, size] : chunks.value()) {
        out << "chunk=" << tag << " offset=" << offset << " size=" << size << '\n';
    }
    return 0;
}

int inspect_resource(const std::vector<std::string_view>& args, std::ostream& out, std::ostream& err) {
    const bool patch = args.size() == 3 && args.back() == "--patch";
    if (!patch && (args.size() != 2 || args.back() == "--patch")) {
        err << "usage: ReSkateStudio res-info <game-root> <asset> [--patch]\n";
        return 2;
    }

    reskate::sdk::FrostbiteAssetManager manager;
    const auto status = manager.load(std::filesystem::path(std::u8string(args[0].begin(), args[0].end())), patch);
    if (!status) {
        err << "error: " << status.message << '\n';
        return 1;
    }
    const auto asset = manager.read_asset(reskate::sdk::AssetKind::Resource, args[1]);
    if (!asset) {
        err << "error: " << asset.status().message << '\n';
        return 1;
    }

    const auto& [bytes, superbundle, bundle, encoded_size, resource_type] = asset.value();
    out << "name=" << args[1] << '\n' << "superbundle=" << superbundle << '\n';
    if (!bundle.empty()) {
        out << "bundle=" << bundle << '\n';
    }
    out << "encoded=" << encoded_size << '\n'
        << "decoded=" << bytes.size() << '\n' << "prefix_hex=";
    constexpr std::size_t prefix_size = 32;
    constexpr std::string_view hex_digits = "0123456789abcdef";
    for (const char byte : std::span(bytes).first(std::min(bytes.size(), prefix_size))) {
        const auto value = static_cast<unsigned char>(byte);
        out << hex_digits[value >> 4] << hex_digits[value & 0x0f];
    }
    out << '\n';
    return 0;
}

int inspect_mesh(const std::vector<std::string_view>& args, std::ostream& out, std::ostream& err) {
    const bool patch = !args.empty() && args.back() == "--patch";
    const auto positional_end = args.size() - patch;
    const bool ebx = positional_end && args[positional_end - 1] == "--ebx";
    const auto count = positional_end - ebx;
    std::size_t lod = 0;
    if (count == 3) {
        const auto value = args[2];
        const auto end = value.data() + value.size();
        const auto parsed = std::from_chars(value.data(), end, lod);
        if (parsed.ec != std::errc{} || parsed.ptr != end) {
            err << "error: LOD must be a nonnegative integer.\n";
            return 2;
        }
    } else if (count != 2) {
        err << "usage: ReSkateStudio mesh-info <game-root> <asset> [lod] [--ebx] [--patch]\n";
        return 2;
    }
    reskate::sdk::FrostbiteAssetManager manager;
    const auto status = manager.load(std::filesystem::path(std::u8string(args[0].begin(), args[0].end())), patch);
    if (!status) {
        err << "error: " << status.message << '\n';
        return 1;
    }
    auto asset = manager.read_asset(ebx ? reskate::sdk::AssetKind::Ebx : reskate::sdk::AssetKind::Resource, args[1]);
    if (asset && ebx) {
        const auto rid = reskate::sdk::read_ebx_mesh_resource(asset.value().bytes);
        if (!rid) {
            err << "error: No reflected MeshSetResource link found.\n";
            return 1;
        }
        asset = manager.read_resource(*rid);
    }
    if (!asset) {
        err << "error: " << asset.status().message << '\n';
        return 1;
    }
    const auto mesh = reskate::sdk::read_mesh_lod(manager, asset.value(), lod);
    if (!mesh) {
        err << "error: " << mesh.status().message << '\n';
        return 1;
    }
    const auto& decoded = mesh.value();
    out << "name=" << args[1] << "\nlod=" << lod << "\nlods=" << decoded.lod_count
        << "\nsections=" << decoded.sections.size() << '\n'
        << "bounds-min=" << decoded.bounds_min[0] << ',' << decoded.bounds_min[1] << ',' << decoded.bounds_min[2] << '\n'
        << "bounds-max=" << decoded.bounds_max[0] << ',' << decoded.bounds_max[1] << ',' << decoded.bounds_max[2] << '\n';
    std::size_t vertex_count = 0;
    std::size_t triangle_count = 0;
    for (const auto& section : decoded.sections) {
        out << "material=" << section.material_name << " key=" << section.material_key
            << " vertices=" << section.positions.size() << " triangles=" << section.indices.size() / 3 << '\n';
        vertex_count += section.positions.size();
        triangle_count += section.indices.size() / 3;
    }
    out << "vertices=" << vertex_count << "\ntriangles=" << triangle_count << '\n';
    return 0;
}

std::string to_utf8(std::wstring_view text) {
    if (text.empty()) {
        return {};
    }

    const auto length = static_cast<int>(text.size());
    const int size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), length,
                                         nullptr, 0, nullptr, nullptr);
    if (size == 0) {
        throw std::runtime_error("could not decode command-line argument");
    }

    std::string result(size, '\0');
    if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), length,
                            result.data(), size, nullptr, nullptr) != size) {
        throw std::runtime_error("could not decode command-line argument");
    }
    return result;
}

bool valid_handle(HANDLE handle) {
    return handle != nullptr && handle != INVALID_HANDLE_VALUE;
}

void write_output(HANDLE handle, std::string_view text) {
    if (!valid_handle(handle) || text.empty()) {
        return;
    }

    DWORD mode = 0;
    DWORD written = 0;
    if (GetConsoleMode(handle, &mode)) {
        const auto length = static_cast<int>(text.size());
        const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), length, nullptr, 0);
        std::wstring wide(size, L'\0');
        if (size != 0 && MultiByteToWideChar(CP_UTF8, 0, text.data(), length, wide.data(), size)) {
            WriteConsoleW(handle, wide.data(), static_cast<DWORD>(wide.size()), &written, nullptr);
        }
        return;
    }

    while (!text.empty() &&
           WriteFile(handle, text.data(), static_cast<DWORD>(text.size()), &written, nullptr) &&
           written != 0) {
        text.remove_prefix(written);
    }
}

int run_cli(int count, wchar_t* const* arguments) {
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    HANDLE err = GetStdHandle(STD_ERROR_HANDLE);
    if (!valid_handle(out) || !valid_handle(err)) {
        AttachConsole(ATTACH_PARENT_PROCESS);
        if (!valid_handle(out)) {
            out = GetStdHandle(STD_OUTPUT_HANDLE);
        }
        if (!valid_handle(err)) {
            err = GetStdHandle(STD_ERROR_HANDLE);
        }
    }

    try {
        std::vector<std::string> storage;
        storage.reserve(count - 1);
        for (int index = 1; index < count; ++index) {
            storage.push_back(to_utf8(arguments[index]));
        }
        const std::vector<std::string_view> args(storage.begin(), storage.end());

        reskate::core::CliDispatcher dispatcher;
        dispatcher.register_command("assets", index_assets);
        dispatcher.register_command("asset-cache", asset_cache);
        dispatcher.register_command("find-name", find_name);
        dispatcher.register_command("res-info", inspect_resource);
        dispatcher.register_command("mesh-info", inspect_mesh);
        dispatcher.register_command("initfs-info", initfs_info);
        dispatcher.register_command("initfs-replace", initfs_edit<InitFsEdit::Export>);
        dispatcher.register_command("initfs-stage", initfs_edit<InitFsEdit::Stage>);
        dispatcher.register_command("initfs-project-set", initfs_edit<InitFsEdit::SaveProject>);
        dispatcher.register_command("initfs-stage-project", initfs_stage_project);
        dispatcher.register_command("deploy-mod", deploy_mod);
        dispatcher.register_command("export-fbmod", export_fbmod);
        dispatcher.register_command("mod-overlaps", mod_overlaps);
        dispatcher.register_command("ebx", [](const auto& args, auto& out, auto& err) {
            return inspect_ebx(args, out, err);
        });
        dispatcher.register_command("ebx-values", [](const auto& args, auto& out, auto& err) {
            return inspect_ebx(args, out, err, true);
        });
        dispatcher.register_command("read", [](const auto& args, auto& out, auto& err) {
            return read_asset(args, out, err, false);
        });
        dispatcher.register_command("extract", [](const auto& args, auto& out, auto& err) {
            return read_asset(args, out, err, true);
        });
        std::ostringstream stdout_text;
        std::ostringstream stderr_text;
        const int code = dispatcher.dispatch(args, stdout_text, stderr_text);
        write_output(out, stdout_text.view());
        write_output(err, stderr_text.view());
        return code;
    } catch (const std::exception& error) {
        write_output(err, "error: ");
        write_output(err, error.what());
        write_output(err, "\n");
        return 1;
    }
}

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show_command) {
    int count = 0;
    const std::unique_ptr<wchar_t*, decltype(&LocalFree)> args(
        CommandLineToArgvW(GetCommandLineW(), &count), &LocalFree);
    if (!args) {
        return 1;
    }
    if (count > 1) {
        return run_cli(count, args.get());
    }
    return reskate::studio::run_workspace(instance, show_command);
}
