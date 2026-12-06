#include "reskate/sdk/sdk.hpp"

#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace {

using namespace std::string_literals;
using namespace reskate::sdk;

void require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void save(const std::filesystem::path& path, const std::string& bytes) {
    std::ofstream stream(path, std::ios::binary);
    stream.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    require(static_cast<bool>(stream), "could not write fixture");
}

std::string envelope(std::uint8_t version) {
    std::string result(0x22c, '\0');
    result.replace(0, 4, "\x00\xd1\xce\x01"s);
    result[3] = static_cast<char>(version);
    return result;
}

std::string db_container(std::string header, std::string payload) {
    auto size = payload.size() + 1;
    while (size >= 128) {
        header.push_back(static_cast<char>((size & 127) | 128));
        size >>= 7;
    }
    header.push_back(static_cast<char>(size));
    return header + payload + '\0';
}

std::string layout(std::string_view index, bool with_chunk = true, std::string_view file_table = {}) {
    const auto bundle = db_container("\x82"s, "\x07name\x00\x0aWin32/map\x00"s);
    const auto package = db_container("\x82"s, "\x07name\x00\x05" "base\x00"s + std::string(index));
    const auto chunks = db_container("\x01installChunks\x00"s, with_chunk ? package : "");
    const auto manifest = db_container("\x02installManifest\x00"s, chunks);
    return envelope(1) + db_container("\x82"s, db_container("\x01superBundles\x00"s, bundle) +
                                         manifest + std::string(file_table));
}

void append_be32(std::string& data, std::uint32_t value) {
    for (int shift : {24, 16, 8, 0}) {
        data.push_back(static_cast<char>(value >> shift));
    }
}

void write_extraction_fixture(const std::filesystem::path& root, bool patch) {
    const auto directory = root / (patch ? "Patch" : "Data");
    std::filesystem::create_directories(directory / "Win32");
    save(directory / "layout.toc", layout(
        "\x08persistentIndex\x00\x34\x12\x00\x00\x07installBundle\x00\x06Win32\x00"s,
        true, "\x13layeredInstallChunkFiles\x00\x00"s));

    const auto payload = patch ? "patch asset"s : "base asset"s;
    auto metadata = "\0\0\0\x44\xd6\x8e\x79\x9d\x01\0\0\0\x01\0\0\0"s;
    metadata += std::string(8, '\0') + "\x3c\0\0\0"s + std::string(32, '\0');
    metadata.push_back(static_cast<char>(payload.size()));
    metadata += "\0\0\0example\0"s;
    const auto metadata_size = static_cast<std::uint32_t>(metadata.size());

    std::string block;
    append_be32(block, static_cast<std::uint32_t>(payload.size()));
    append_be32(block, static_cast<std::uint32_t>(payload.size()));
    const auto cas = metadata + block + payload;
    save(directory / "Win32" / "cas_01.cas", cas);

    auto toc = envelope(1);
    for (const auto word : {48u, 52u, 1u, 0u, 0u, 0u, 0u, 0u, 68u, 0u, 0u, 0u}) {
        append_be32(toc, word);
    }
    for (const auto word : {0xffffffffu, 0u, 0x4000003eu, 0u, 72u}) {
        append_be32(toc, word);
    }
    toc += "map\0"s;
    for (const auto word : {0u, 0u, 60u, 2u, 36u, 36u, 36u, 0u, 2u,
                            patch ? 0x00010000u : 0u, 0x12340001u, 0u, metadata_size, metadata_size,
                            static_cast<std::uint32_t>(block.size() + payload.size())}) {
        append_be32(toc, word);
    }
    toc += "\x01\0"s;
    save(directory / "Win32" / "map.toc", toc);

    if (!patch) {
        const auto broken = root / "broken";
        std::filesystem::create_directories(broken / "Data" / "Win32");
        std::filesystem::copy_file(directory / "layout.toc", broken / "Data" / "layout.toc",
                                   std::filesystem::copy_options::overwrite_existing);
        save(broken / "Data" / "Win32" / "map.toc", toc);
        save(broken / "Data" / "Win32" / "cas_01.cas", cas.substr(0, cas.size() - 1));
    }
}

std::string plain_toc(std::uint8_t version, bool compact = false) {
    auto bytes = envelope(version);
    // Header, one bundle hash and row, two chunk hashes and GUID rows, one CAS location, and the name.
    const auto name_offset = compact ? 128u : 132u;
    const auto location_words = compact ? 3u : 4u;
    for (const auto word : {48u, 52u, 1u, 68u, 76u, 2u, 116u, 116u, name_offset, 116u, location_words, 3u}) {
        append_be32(bytes, word);
    }
    for (const auto word : {0xffffffffu, 0u, 0x40000001u, 0u, name_offset + 4u, 0xffffffffu, 0xfffffffeu}) {
        append_be32(bytes, word);
    }
    bytes += "\x01"s + std::string(15, '\0');
    append_be32(bytes, 0x80000000u);
    bytes += "\x02"s + std::string(15, '\0');
    append_be32(bytes, 0xffffffffu);
    if (!compact) {
        append_be32(bytes, 0x0001abcd);
    }
    for (const auto word : {compact ? 0x00013402u : 0x12340002u, 123u, 456u}) {
        append_be32(bytes, word);
    }
    return bytes + "map\0x"s;
}

std::string compressed_toc(std::uint32_t left_node) {
    auto bytes = envelope(1);
    for (const std::uint32_t word : {60, 64, 1, 0, 0, 0, 80, 80, 80, 80, 0, 4, 1, 2, 84}) {
        append_be32(bytes, word);
    }
    for (const std::uint32_t word : {0xffffffffu, 0u, 0x40000001u, 0u, 92u, 2u, left_node, 0xffffffffu}) {
        append_be32(bytes, word);
    }
    return bytes + 'x';
}

void check_layouts(const std::filesystem::path& root) {
    const auto path = root / "Data" / "layout.toc";
    save(path, layout("", true, "\x13layeredInstallChunkFiles\x00\x00"s));
    require(detect_build_profile(root).layout_kind == BuildLayoutKind::PersistentCatalog,
            "layered install chunk file table failed to identify persistent layout");
    save(path, layout("", true, "\x13unlayeredInstallChunkFiles\x00\x00"s));
    require(detect_build_profile(root).layout_kind == BuildLayoutKind::PersistentCatalog,
            "unlayered install chunk file table failed to identify persistent layout");
    save(path, layout("", false));
    require(detect_build_profile(root).layout_kind == BuildLayoutKind::AutoDetect,
            "empty install chunk list was classified as compact");
    save(path, layout("", true, "\x06layeredInstallChunkFiles\x00\x01"s));
    require(detect_build_profile(root).layout_kind == BuildLayoutKind::AutoDetect,
            "wrongly typed install chunk file table selected a profile");
    save(path, layout("\x08persistentIndex\x00\x11\x22\x33\x44"s));
    require(detect_build_profile(root).layout_kind == BuildLayoutKind::LegacyCompactCatalog,
            "manifest without archive tables did not select compact layout");
}

void check_tocs(const std::filesystem::path& root) {
    const auto path = root / "Data" / "Win32" / "map.toc";
    for (const auto version : {std::uint8_t{1}, std::uint8_t{3}}) {
        save(path, plain_toc(version));
        const auto toc = read_binary_toc(path);
        require(toc && toc.value().flags == 3, "valid TOC was rejected");
        const auto& bundles = toc.value().bundles;
        const auto& chunks = toc.value().chunks;
        require(bundles.size() == 1 && bundles[0].name == "map" && bundles[0].offset == 136 &&
                    bundles[0].size == 1 && bundles[0].load_flag == 1,
                "inline bundle record decoded incorrectly");
        require(chunks.size() == 2 && chunks[0].guid.bytes.back() == 1 && chunks[0].location &&
                    chunks[0].location->cas_id == 0x0001abcd12340002ull &&
                    chunks[0].location->offset == 123 && chunks[0].location->size == 456 && !chunks[1].location,
                "CAS location or removal record decoded incorrectly");
    }
    save(path, plain_toc(1, true));
    const auto game_layout = read_game_layout(root, false);
    require(static_cast<bool>(game_layout), "could not read fixture layout");
    const auto game_tocs = read_game_tocs(root, game_layout.value());
    require(game_tocs && game_tocs.value().base.size() == 1 && game_tocs.value().base[0].toc,
            "layout did not lead to its superbundle TOC");
    const auto& location = game_tocs.value().base[0].toc->chunks[0].location;
    require(location && location->cas_id == 0x00013402u &&
                location->offset == 123 && location->size == 456,
            "compact TOC location decoded incorrectly");

    save(path, compressed_toc(~std::uint32_t{'a'}));
    const auto compressed = read_binary_toc(path);
    require(compressed && compressed.value().bundles.size() == 1 &&
                compressed.value().bundles[0].name == "a",
            "Huffman name decoded incorrectly");
    save(path, compressed_toc(0));
    require(!read_binary_toc(path), "cyclic Huffman branch was accepted");

    auto invalid = plain_toc(1);
    invalid[0x22c + 95] = 1; // Index now starts one word into a four-word location table.
    save(path, invalid);
    require(!read_binary_toc(path), "out-of-range chunk location was accepted");
    invalid = plain_toc(1);
    invalid.pop_back();
    save(path, invalid);
    require(!read_binary_toc(path), "truncated inline bundle was accepted");
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 2 && argc != 3) {
        return 2;
    }
    try {
        const std::filesystem::path root(argv[1]);
        if (argc == 3 && std::string_view(argv[2]) == "--extraction-fixture") {
            write_extraction_fixture(root, false);
            write_extraction_fixture(root, true);
            FrostbiteAssetManager manager;
            for (const bool patch : {false, true}) {
                require(static_cast<bool>(manager.load(root, patch)), "could not load extraction fixture");
                const auto index = manager.index_assets();
                require(index && index.value().records.size() == 1, "index did not merge duplicate assets");
                const auto& record = index.value().records.front();
                require(record.kind == AssetKind::Ebx && record.name == "example" &&
                            record.encoded_size == (patch ? 19u : 18u),
                        "indexed record does not match the active asset layer");
            }
            return 0;
        }
        std::filesystem::create_directories(root / "Data" / "Win32");
        check_layouts(root);
        check_tocs(root);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
