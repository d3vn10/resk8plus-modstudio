#include "reskate/sdk/ebx.hpp"
#include "reskate/sdk/texture.hpp"

#include <algorithm>
#include <array>
#include <iostream>

int main(int argc, char** argv) {
    if (argc != 2) {
        return 1;
    }
    using namespace reskate::sdk;
    constexpr auto name = "_examples/rendering/easc_refenv/textures/frostbite/easc_refasset_frostbite_logo_color";
    FrostbiteAssetManager manager;
    const auto loaded = manager.load(argv[1]);
    if (!loaded) {
        std::cerr << loaded.message << '\n';
        return 1;
    }
    const auto resource = manager.read_asset(AssetKind::Resource, name);
    const auto ebx = manager.read_asset(AssetKind::Ebx, name);
    const auto rid = ebx ? read_ebx_texture_resource(ebx.value().bytes) : std::nullopt;
    if (!resource || !rid) {
        std::cerr << "Missing logo resource or texture EBX ResourceRef. "
                  << resource.status().message << ebx.status().message << '\n';
        return 1;
    }
    const auto linked = manager.read_resource(*rid);
    if (!linked || linked.value().bytes != resource.value().bytes) {
        std::cerr << "The logo EBX did not resolve to the expected RES. " << linked.status().message << '\n';
        return 1;
    }
    const auto preview = read_texture_preview(manager, linked.value());
    if (!preview) {
        std::cerr << preview.status().message << '\n';
        return 1;
    }
    const auto& image = preview.value();
    if (image.width != 2048 || image.height != 2048 || image.mip != 0 || image.format != "BC3") {
        std::cerr << "Unexpected logo dimensions, mip, or format.\n";
        return 1;
    }
    // Pixel samples from the reference Studio PNG, in BGRA order.
    const auto matches = [&](int x, int y, const std::array<std::uint8_t, 4>& expected) {
        const auto start = image.bgra.begin() + (y * image.width + x) * 4;
        if (std::equal(expected.begin(), expected.end(), start)) {
            return true;
        }
        std::cerr << "Unexpected pixel at " << x << ',' << y << ':';
        for (int i = 0; i < 4; ++i) {
            std::cerr << ' ' << static_cast<int>(start[i]);
        }
        std::cerr << '\n';
        return false;
    };
    return matches(0, 0, {25, 26, 25, 255}) && matches(1024, 1024, {255, 255, 255, 255}) ? 0 : 1;
}
