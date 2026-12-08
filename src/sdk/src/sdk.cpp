#include "reskate/sdk/sdk.hpp"

#include <windows.h>
#include <bcrypt.h>

#include <fstream>

namespace reskate::sdk {

std::optional<std::string> executable_fingerprint(const std::filesystem::path& game_root) {
    std::ifstream file(game_root / "Skate.exe", std::ios::binary);
    if (!file) {
        return std::nullopt;
    }

    struct Hash {
        BCRYPT_HASH_HANDLE handle = nullptr;
        ~Hash() {
            if (handle) {
                BCryptDestroyHash(handle);
            }
        }
    } hash;
    if (!BCRYPT_SUCCESS(BCryptCreateHash(
            BCRYPT_SHA256_ALG_HANDLE, &hash.handle, nullptr, 0, nullptr, 0, 0))) {
        return std::nullopt;
    }

    std::array<unsigned char, 64 * 1024> buffer;
    while (file.read(reinterpret_cast<char*>(buffer.data()), buffer.size()) || file.gcount() > 0) {
        if (!BCRYPT_SUCCESS(BCryptHashData(
                hash.handle, buffer.data(), static_cast<ULONG>(file.gcount()), 0))) {
            return std::nullopt;
        }
    }
    if (file.bad() || !file.eof()) {
        return std::nullopt;
    }

    std::array<unsigned char, 32> digest;
    if (!BCRYPT_SUCCESS(BCryptFinishHash(hash.handle, digest.data(), static_cast<ULONG>(digest.size()), 0))) {
        return std::nullopt;
    }
    constexpr std::string_view hex = "0123456789abcdef";
    std::string id;
    id.reserve(digest.size() * 2);
    for (const auto byte : digest) {
        id.push_back(hex[byte >> 4]);
        id.push_back(hex[byte & 0xf]);
    }
    return id;
}

namespace {

BuildProfile make_build_profile(const std::filesystem::path& root, BuildLayoutKind layout_kind) {
    return {executable_fingerprint(root).value_or("default"), layout_kind};
}

}  // namespace

BuildProfile detect_build_profile(const std::filesystem::path& game_root) {
    const auto layout = read_game_layout(game_root, false);
    return make_build_profile(game_root, layout ? layout.value().base.layout_kind : BuildLayoutKind::AutoDetect);
}

core::Status FrostbiteAssetManager::load(const std::filesystem::path& game_root, bool include_patch,
                                        const ExternalBundleFiles& external_bundle_files) {
    auto layout = read_game_layout(game_root, include_patch);
    if (!layout) {
        return layout.status();
    }
    auto tocs = read_game_tocs(game_root, layout.value());
    if (!tocs) {
        return tocs.status();
    }
    for (auto* layer : {&tocs.value().base, &tocs.value().patch}) {
        for (auto& superbundle : *layer) {
            const auto source = external_bundle_files.find(superbundle.file.lexically_relative(game_root));
            if (source != external_bundle_files.end() && !source->second.empty()) {
                superbundle.external_bundle_file = game_root / source->second;
            }
        }
    }
    profile_ = make_build_profile(game_root, layout.value().layout_kind());
    game_root_ = game_root;
    layout_ = std::move(layout).value();
    tocs_ = std::move(tocs).value();
    return core::Status::Ok();
}

}  // namespace reskate::sdk
