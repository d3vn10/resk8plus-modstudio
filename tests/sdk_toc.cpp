#include "reskate/sdk/sdk.hpp"
#include "reskate/sdk/initfs.hpp"

#ifdef RESKATE_ENABLE_CAS_CODECS
#include <lz4.h>
#include <zlib.h>
#include <zstd.h>
#endif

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

std::string initfs_fixture(std::string first_payload, std::string second_payload = "\x0c\x22"s) {
    const auto item = [](std::string name, std::string payload) {
        const auto name_field = "\x07name\x00\x10"s + name + '\0';
        auto blob = "\x13payload\x00"s;
        if (payload.size() >= 128) {
            blob.push_back(static_cast<char>((payload.size() & 127) | 128));
            blob.push_back(static_cast<char>(payload.size() >> 7));
        } else {
            blob.push_back(static_cast<char>(payload.size()));
        }
        return db_container("\x82"s, db_container("\x02$file\x00"s,
            name_field + blob + payload + "\x08" "extra\x00\x01\x02\x03\x04"s));
    };
    auto header = envelope(1);
    header.back() = '\x42';
    return header + db_container("\x81"s, item("scripts/one.lua", std::move(first_payload)) +
                                             item("scripts/two.lua", std::move(second_payload)));
}

void check_initfs_replacement(const std::filesystem::path& root) {
    const InitFsKey key{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
    const std::vector<std::uint8_t> original_payload{0, 255, 3};
    const std::vector<std::uint8_t> replacement(180, 0xa5);
    const auto plaintext = initfs_fixture("\x00\xff\x03"s);
    // Independently encrypted with .NET AES-CBC and PKCS#7 padding using key 00..0f as the IV.
    const auto encrypted = plaintext.substr(0, 0x22c) + db_container("\x82"s,
        "\x13" "encrypted\x00\x80\x01"
        "\xef\x3c\x4b\xc0\xbb\x6a\x91\xfe\xc1\xca\x09\xfa\x35\xa0\x96\xd6"
        "\xb9\x3f\x9a\xaa\xd4\x91\x35\x46\xba\xf5\x59\xce\x09\xe2\xda\x4a"
        "\x60\xd5\xe3\x98\xbf\xa3\xa5\x6c\xb4\x53\x1a\x56\x59\x3c\xeb\xd1"
        "\x4b\xd3\xe4\xc9\x9c\xc8\xdb\x7e\x69\xf1\xbf\xf3\x6a\x0a\x67\x58"
        "\x89\x9e\xf3\x7a\x2c\xf5\xa3\x51\xb9\x96\x36\x2d\x48\xda\x43\xa7"
        "\xc7\xd4\xa8\xbf\x6c\xf5\xa7\x96\x0a\x9c\x75\xbd\xf7\x92\xdf\x55"
        "\x1b\x7e\x9b\xce\x41\x0f\x0b\x51\x36\xb2\x98\x7d\xcc\xac\x1d\x30"
        "\x0c\x04\x02\x4e\x71\xe9\xc0\x61\x2b\xbf\xda\x2f\x52\xc9\x4b\xc5"s);
    const auto source = root / "initfs-source";
    const auto edited = root / "initfs-edited";
    for (const auto* archive : {&plaintext, &encrypted}) {
        save(source, *archive);
        const auto replace = [&](std::span<const std::uint8_t> bytes) {
            return replace_initfs_entry(source, key, "scripts/one.lua", bytes);
        };
        const auto unchanged = replace(original_payload);
        require(unchanged && std::string(unchanged.value().begin(), unchanged.value().end()) == *archive,
                "same-size InitFS replacement changed wire bytes");
        require(!replace_initfs_entry(source, key, "scripts/missing.lua", replacement),
                "missing InitFS entry was accepted");
        const auto update = replace(replacement);
        require(static_cast<bool>(update), "InitFS replacement failed");
        const std::string bytes(update.value().begin(), update.value().end());
        require(bytes.substr(0, 0x22c) == archive->substr(0, 0x22c) && bytes[0x22c] == (*archive)[0x22c],
                "InitFS header or wrapper changed");
        if (archive == &plaintext) {
            require(bytes == initfs_fixture(std::string(180, '\xa5')),
                    "InitFS plaintext edit changed an unrelated field");
        }
        save(edited, bytes);
        const auto entries = read_initfs(edited, key);
        require(entries && entries.value().size() == 2 &&
                entries.value()[0].name == "scripts/one.lua" && entries.value()[0].payload == replacement &&
                entries.value()[1].name == "scripts/two.lua" &&
                entries.value()[1].payload == std::vector<std::uint8_t>{12, 34},
                "InitFS edit did not round-trip");
        const auto old_entries = read_initfs(source, key);
        require(old_entries && old_entries.value()[0].payload == original_payload,
                "InitFS source archive changed");
        const auto empty = replace({});
        require(static_cast<bool>(empty), "empty InitFS replacement was rejected");
        save(edited, std::string(empty.value().begin(), empty.value().end()));
        const auto emptied = read_initfs(edited, key);
        require(emptied && emptied.value()[0].payload.empty(), "empty InitFS replacement did not round-trip");
        const std::array batch{InitFsReplacement{"scripts/two.lua", {}},
                               InitFsReplacement{"scripts/one.lua", replacement}};
        const auto updated_batch = replace_initfs_entries(source, key, batch);
        require(static_cast<bool>(updated_batch), "batch InitFS replacement failed");
        save(edited, std::string(updated_batch.value().begin(), updated_batch.value().end()));
        const auto batch_entries = read_initfs(edited, key);
        require(batch_entries && batch_entries.value().size() == 2 &&
                batch_entries.value()[0].payload == replacement && batch_entries.value()[1].payload.empty(),
                "batch InitFS replacement did not round-trip");
        auto invalid_batch = batch;
        invalid_batch[1].name = batch[0].name;
        require(!replace_initfs_entries(source, key, invalid_batch), "duplicate InitFS replacement was accepted");
        invalid_batch[1].name = "scripts/missing.lua";
        require(!replace_initfs_entries(source, key, invalid_batch), "partial InitFS batch was accepted");
        save(source, archive->substr(0, archive->size() - 1));
        require(!replace(replacement), "truncated InitFS fixture was accepted");
    }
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

#ifdef RESKATE_ENABLE_CAS_CODECS
std::string compress_fixture(std::uint32_t codec, const std::string& payload) {
    std::string output(128, '\0');
    if (codec == 0x02) {
        auto size = static_cast<uLongf>(output.size());
        require(compress(reinterpret_cast<Bytef*>(output.data()), &size,
                         reinterpret_cast<const Bytef*>(payload.data()),
                         static_cast<uLong>(payload.size())) == Z_OK, "zlib fixture compression failed");
        output.resize(size);
    } else if (codec == 0x09) {
        const auto size = LZ4_compress_default(payload.data(), output.data(),
            static_cast<int>(payload.size()), static_cast<int>(output.size()));
        require(size > 0, "LZ4 fixture compression failed");
        output.resize(size);
    } else {
        const auto size = ZSTD_compress(output.data(), output.size(), payload.data(), payload.size(), 1);
        require(!ZSTD_isError(size), "Zstandard fixture compression failed");
        output.resize(size);
    }
    return output;
}
#endif

void write_extraction_fixture(const std::filesystem::path& root, bool patch,
                              std::uint32_t codec = 0, bool wrong_size = false, bool with_chunks = false,
                              bool external = false) {
    const auto directory = root / (patch ? "Patch" : "Data");
    std::filesystem::create_directories(directory / "Win32");
    save(directory / "layout.toc", external ? layout("\x07installBundle\x00\x06Win32\x00"s) : layout(
        "\x08persistentIndex\x00\x34\x12\x00\x00\x07installBundle\x00\x06Win32\x00"s,
        true, "\x13layeredInstallChunkFiles\x00\x00"s));

    const auto payload = patch ? "patch asset"s : "base asset"s;
    const auto chunk_count = with_chunks ? 3u : 0u;
    const auto toc_chunk_count = chunk_count - (with_chunks && patch ? 1u : 0u);
    const auto count = 1 + chunk_count;
    const auto strings_offset = 36 + count * 20 + 8 + chunk_count * 24;
    std::string metadata;
    append_be32(metadata, strings_offset + 8 - 4);
    append_be32(metadata, 0xd68e799d);
    const auto append_le32 = [](std::string& bytes, std::uint32_t value) {
        for (int shift : {0, 8, 16, 24}) {
            bytes.push_back(static_cast<char>(value >> shift));
        }
    };
    for (const auto word : {count, 1u, 0u, chunk_count, strings_offset - 4, 0u, 0u}) {
        append_le32(metadata, word);
    }
    metadata.append(count * 20, '\0');
    append_le32(metadata, 0);
    append_le32(metadata, static_cast<std::uint32_t>(payload.size()));
    for (std::uint32_t id = 1; id <= chunk_count; ++id) {
        metadata.append(15, '\0');
        metadata.push_back(static_cast<char>(id));
        metadata.append(8, '\0');
    }
    metadata += "example\0"s;
    const auto metadata_size = static_cast<std::uint32_t>(metadata.size());

    auto encoded = payload;
#ifdef RESKATE_ENABLE_CAS_CODECS
    if (codec != 0) {
        encoded = compress_fixture(codec, payload);
    }
#endif
    std::string block;
    append_be32(block, static_cast<std::uint32_t>(payload.size()) - (wrong_size ? 1u : 0u));
    append_be32(block, (codec << 24) | static_cast<std::uint32_t>(encoded.size()));
    block += encoded;
    auto cas = metadata + block;
    const auto toc_payload = patch ? "patch TOC chunk"s : "base TOC chunk"s;
    const auto toc_chunk_offset = static_cast<std::uint32_t>(cas.size());
    if (with_chunks) {
        append_be32(cas, static_cast<std::uint32_t>(toc_payload.size()));
        append_be32(cas, static_cast<std::uint32_t>(toc_payload.size()));
        cas += toc_payload;
    }
    save(directory / "Win32" / "cas_01.cas", cas);

    const auto cas_flags = patch ? 0x00010000u : 0u;
    const auto location_count = count + 1;
    const auto flags_offset = 36 + (external ? 4 : 8) + location_count * 8;
    const auto bundle_size = flags_offset + location_count;
    const auto chunk_hashes = 72 + bundle_size;
    const auto chunk_guids = chunk_hashes + toc_chunk_count * 4;
    const auto chunk_locations = chunk_guids + toc_chunk_count * 20;
    auto toc = envelope(1);
    for (const auto word : {48u, 52u, 1u, chunk_hashes, chunk_guids, toc_chunk_count,
                            chunk_locations, chunk_locations, 68u, chunk_locations,
                            with_chunks ? (external ? 3u : 4u) : 0u, 0u}) {
        append_be32(toc, word);
    }
    constexpr auto external_offset = 13u;
    for (const auto word : {0xffffffffu, 0u, (external ? 0u : 0x40000000u) | bundle_size, 0u,
                            external ? external_offset : 72u}) {
        append_be32(toc, word);
    }
    toc += "map\0"s;
    for (const auto word : {0u, 0u, flags_offset, location_count, 36u, 36u, 36u, 0u, location_count}) {
        append_be32(toc, word);
    }
    if (!external) {
        append_be32(toc, cas_flags);
    }
    const auto cas_id = external ? (cas_flags | 1u) : 0x12340001u;
    for (const auto word : {cas_id, 0u, metadata_size}) {
        append_be32(toc, word);
    }
    // Point bundle-local chunks at the EBX block to give them distinguishable bytes.
    for (std::uint32_t i = 0; i < count; ++i) {
        append_be32(toc, metadata_size);
        append_be32(toc, static_cast<std::uint32_t>(block.size()));
    }
    toc.push_back('\x01');
    toc.append(count, '\0');
    if (external) {
        save(directory / "Win32" / "bundle-data.bin",
             std::string(external_offset, '\xff') + toc.substr(0x22c + 72));
        toc.resize(0x22c + 72);
    }
    if (with_chunks) {
        // Patch omits chunk 3 from its TOC so its bundle entry competes with the base TOC.
        for (std::uint32_t i = 0; i < toc_chunk_count; ++i) {
            append_be32(toc, ~i);
        }
        for (std::uint32_t id = 1; id <= toc_chunk_count; ++id) {
            toc.push_back(static_cast<char>(id));
            toc.append(15, '\0');
            append_be32(toc, patch && id == 2 ? 0xffffffffu : 0x80000000u);
        }
        if (!external) {
            append_be32(toc, cas_flags);
        }
        for (const auto word : {cas_id, toc_chunk_offset,
                                8u + static_cast<std::uint32_t>(toc_payload.size())}) {
            append_be32(toc, word);
        }
    }
    save(directory / "Win32" / "map.toc", toc);

    if (!patch && codec == 0 && !external) {
        const auto broken = root / "broken";
        std::filesystem::create_directories(broken / "Data" / "Win32");
        std::filesystem::copy_file(directory / "layout.toc", broken / "Data" / "layout.toc",
                                   std::filesystem::copy_options::overwrite_existing);
        save(broken / "Data" / "Win32" / "map.toc", toc);
        save(broken / "Data" / "Win32" / "cas_01.cas", cas.substr(0, toc_chunk_offset - 1));
    }
}

void check_external_bundle(const std::filesystem::path& root) {
    write_extraction_fixture(root, false, 0, false, false, true);
    FrostbiteAssetManager manager;
    const FrostbiteAssetManager::ExternalBundleFiles sources{
        {"Data/Win32/map.toc", "Data/Win32/bundle-data.bin"}};
    require(static_cast<bool>(manager.load(root, false, sources)), "could not load external bundle fixture");
    require(manager.profile().layout_kind == BuildLayoutKind::LegacyCompactCatalog,
            "external bundle fixture must use compact locations");
    const auto index = manager.index_assets();
    require(index && index.value().records.size() == 1 && index.value().records[0].name == "example",
            "index did not read the external bundle");
    const auto asset = manager.read_asset(AssetKind::Ebx, "example");
    require(asset && std::string(asset.value().bytes.begin(), asset.value().bytes.end()) == "base asset",
            "named read did not decode the external bundle asset");

    const auto file = root / sources.begin()->second;
    std::filesystem::resize_file(file, std::filesystem::file_size(file) - 1);
    require(!manager.index_assets(), "index accepted a truncated external bundle");
    require(!manager.read_asset(AssetKind::Ebx, "example"), "named read accepted a truncated external bundle");
    require(static_cast<bool>(manager.load(root, false)), "could not reload external bundle fixture");
    const auto missing = manager.index_assets();
    require(!missing && missing.status().message.find("external bundle file required") != std::string::npos,
            "reload retained an external source or omitted the missing-source diagnostic");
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
    save(root / "Skate.exe", "abc");
    const auto profile = detect_build_profile(root);
    require(profile.build_id == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad" &&
                profile.layout_kind == BuildLayoutKind::LegacyCompactCatalog,
            "executable fingerprint changed manifest classification or returned the wrong digest");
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
    FrostbiteAssetManager manager;
    require(manager.load(root, false) && manager.profile().build_id == detect_build_profile(root).build_id,
            "asset manager did not retain the executable fingerprint");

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
        if (argc == 3 && std::string_view(argv[2]) == "--expect-compact-layout") {
            const auto layout = read_game_layout(root, false);
            if (!layout) {
                throw std::runtime_error(layout.status().message);
            }
            require(layout.value().layout_kind() == BuildLayoutKind::LegacyCompactCatalog,
                    "expected a legacy compact catalog in Data/layout.toc");
            std::cout << "recognized legacy compact catalog";
            if (const auto head = layout.value().base.head) {
                std::cout << ", head=" << *head;
            }
            std::cout << '\n';
            return 0;
        }
        if (argc == 3 && std::string_view(argv[2]) == "--extraction-fixture") {
            write_extraction_fixture(root, false, 0, false, true);
            write_extraction_fixture(root, true, 0, false, true);
            save(root / "Data" / "initfs_win32", initfs_fixture("original"));
            save(root / "expected-initfs", initfs_fixture("replacement"));
            save(root / "expected-batch-initfs", initfs_fixture("replacement", ""));
#ifdef RESKATE_ENABLE_CAS_CODECS
            write_extraction_fixture(root / "zlib", false, 0x02);
            write_extraction_fixture(root / "lz4", false, 0x09);
            write_extraction_fixture(root / "zstd", false, 0x0f);
            write_extraction_fixture(root / "zstd-wrong-size", false, 0x0f, true);
#endif
            FrostbiteAssetManager manager;
            for (const bool patch : {false, true}) {
                require(static_cast<bool>(manager.load(root, patch)), "could not load extraction fixture");
                const auto index = manager.index_assets();
                require(index && index.value().records.size() == (patch ? 3u : 4u),
                        "index did not merge duplicate assets and omit removed chunks");
                const auto& records = index.value().records;
                require(records.front().kind == AssetKind::Chunk &&
                            records[patch ? 1 : 3].kind == AssetKind::Ebx,
                        "index listing order changed");
                for (const auto& record : records) {
                    const auto asset = manager.read_asset(record.kind, record.name);
                    require(asset && asset.value().encoded_size == record.encoded_size,
                            "index and read resolved different encoded sizes");
                    const std::string_view bytes(asset.value().bytes.data(), asset.value().bytes.size());
                    if (patch && record.name == "00000000-0000-0000-0000-000000000003") {
                        require(asset.value().bundle == "map" && bytes == "patch asset",
                                "base TOC chunk won over a patch bundle chunk");
                    } else if (record.kind == AssetKind::Chunk) {
                        require(asset.value().bundle.empty() &&
                                    bytes == (patch ? "patch TOC chunk" : "base TOC chunk"),
                                "bundle-local chunk won over the TOC");
                    } else {
                        require(record.name == "example" && asset.value().bundle == "map" &&
                                    bytes == (patch ? "patch asset" : "base asset"),
                                "indexed EBX did not resolve to the active layer");
                    }
                }
                const auto removed = manager.read_asset(AssetKind::Chunk, "00000000-0000-0000-0000-000000000002");
                require(static_cast<bool>(removed) == !patch, "Patch removal did not mask the chunk");
            }
            return 0;
        }
        if (argc == 3) {
            return 2;
        }
        std::filesystem::create_directories(root / "Data" / "Win32");
        check_layouts(root);
        check_tocs(root);
        check_initfs_replacement(root);
        check_external_bundle(root / "external");
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
