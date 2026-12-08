#include "reskate/modding/project.hpp"
#include "reskate/sdk/ebx.hpp"

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string_view>

namespace {

using namespace std::string_view_literals;

std::vector<char> read_bytes(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw std::runtime_error("Could not open test input.");
    }
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

void check(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void check_project_payload(const std::filesystem::path& output, const std::vector<char>& bytes) {
    reskate::modding::EbxProject project;
    project.edits.emplace("test/asset", reskate::modding::ProjectEdit{
        std::make_shared<const std::vector<char>>(bytes), {}});
    const auto saved = reskate::modding::write_ebx_project(output, project);
    check(saved.ok, saved.message);
    const auto reopened = reskate::modding::read_ebx_project(output);
    check(reopened.ok(), reopened.status().message);
    check(*reopened.value().edits.at("test/asset").bytes == bytes, "Project changed the EBX payload.");
}

void check_refl_names(std::vector<char> bytes, const std::string& expected,
                      const std::filesystem::path& output) {
    // Convert the golden RFL2 table to REFL by replacing name hashes with
    // direct string offsets and removing the hash-to-offset table.
    const auto get = [&bytes](std::size_t offset) {
        std::uint32_t value = 0;
        for (unsigned i = 0; i < 4; ++i) {
            value |= static_cast<std::uint32_t>(static_cast<unsigned char>(bytes.at(offset + i))) << (8 * i);
        }
        return value;
    };
    const auto put = [&bytes](std::size_t offset, std::uint32_t value) {
        for (unsigned i = 0; i < 4; ++i) {
            bytes.at(offset + i) = static_cast<char>(value >> (8 * i));
        }
    };
    constexpr std::size_t chunk = 614;
    constexpr std::size_t names = 1330;
    const auto strings = names + 4 + get(names) * 8;
    const auto fix_names = [&](std::size_t table, std::size_t stride) {
        const auto count = get(table);
        for (std::size_t i = 0; i < count; ++i) {
            const auto offset = table + 4 + i * stride;
            auto row = names + 4;
            while (row < strings && get(row) != get(offset)) {
                row += 8;
            }
            check(row < strings, "Missing name in the golden RFL2 table.");
            put(offset, get(row + 4));
        }
    };
    fix_names(826, 16);
    fix_names(990, 12);
    std::copy_n("REFL", 4, bytes.begin() + chunk);
    put(chunk + 4, get(chunk + 4) - static_cast<std::uint32_t>(strings - names));
    bytes.erase(bytes.begin() + names, bytes.begin() + strings);
    put(4, static_cast<std::uint32_t>(bytes.size() - 8));
    check(reskate::sdk::read_ebx_root_type(bytes) == "EventTypeInfoAsset", "REFL root type was not decoded.");
    const auto properties = reskate::sdk::describe_ebx_properties(bytes);
    check(properties.ok() && properties.value() == expected, "REFL property names differed from RFL2.");
    check_project_payload(output, bytes);

    put(830, UINT32_MAX); // Invalid direct offset for the first type name.
    check(!reskate::sdk::describe_ebx_properties(bytes), "Invalid REFL name offset was accepted.");

    std::copy_n("JUNK", 4, bytes.begin() + chunk);
    check(reskate::sdk::inspect_ebx(bytes).ok() && reskate::sdk::read_ebx_root_type(bytes).empty() &&
              !reskate::sdk::describe_ebx_properties(bytes),
          "Reflection-free input did not retain its raw RIFF inspection path.");
    check_project_payload(output, bytes);
}

void check_efix_guid_suffix(std::vector<char> bytes, const std::string& expected,
                            const std::filesystem::path& output) {
    const auto put = [&bytes](std::size_t offset, std::uint32_t value) {
        for (unsigned i = 0; i < 4; ++i) {
            bytes.at(offset + i) = static_cast<char>(value >> (8 * i));
        }
    };
    constexpr std::size_t fixup_header = 382;
    constexpr std::size_t guid_count = 406;
    constexpr std::size_t signature_count = 458;
    bytes.insert(bytes.begin() + signature_count, 16, '\x7f');
    put(guid_count, 4);
    put(fixup_header + 4, 192); // Original 176-byte EFIX plus one GUID.
    put(4, static_cast<std::uint32_t>(bytes.size() - 8));

    check(reskate::sdk::read_ebx_root_type(bytes) == "EventTypeInfoAsset",
          "A trailing unsigned EFIX GUID prevented root lookup.");
    const auto properties = reskate::sdk::describe_ebx_properties(bytes);
    check(properties.ok() && properties.value() == expected, "A trailing EFIX GUID changed decoded properties.");
    check_project_payload(output, bytes);

    put(32 + 0x68, 3); // Point the second instance at the GUID-only slot.
    const auto unsigned_instance = reskate::sdk::describe_ebx_properties(bytes);
    check(unsigned_instance.ok() &&
          unsigned_instance.value().find("Instance 1 = [invalid instance metadata]") != std::string::npos,
          "A GUID-only instance slot was decoded.");
    check(reskate::sdk::read_ebx_root_type(bytes) == "EventTypeInfoAsset",
          "Root lookup depended on the second instance.");
    put(32 + 0x10, 3); // Point the root at the same GUID-only slot.
    const auto unsigned_root = reskate::sdk::describe_ebx_properties(bytes);
    check(reskate::sdk::read_ebx_root_type(bytes).empty() && unsigned_root.ok() &&
              unsigned_root.value().find("Instance 0 = [invalid instance metadata]") != std::string::npos,
          "Root and property readers disagreed on a GUID-only slot.");
}

void check_boxed_values(std::vector<char> bytes) {
    // Reuse the golden file's framing and turn the second instance's Name
    // into a boxed field. Replace its final EBXX array record with a box.
    const auto put = [&bytes](std::size_t offset, std::uint32_t value, std::size_t width) {
        for (std::size_t i = 0; i < width; ++i) {
            bytes.at(offset + i) = static_cast<char>(value >> (8 * i));
        }
    };
    constexpr std::size_t data = 32;
    constexpr std::size_t field = data + 0x68 + 24;
    constexpr std::size_t target = 0x100;
    put(1242, 26 << 5, 2); // Name descriptor flags
    put(field, 0x800001e0, 4);
    put(field + 4, 0xffffffff, 4);
    put(field + 8, data + target - (field + 8), 4);
    put(field + 12, 0, 4);
    put(574, 1, 4);
    put(578, 1, 4);
    put(598, target, 4);
    put(610, 15 << 5, 2);
    put(data + target, 0xffffffd6, 4);

    const auto expect = [&bytes](std::string_view value) {
        const auto result = reskate::sdk::describe_ebx_properties(bytes);
        check(result.ok() && result.value().find(value) != std::string::npos,
              "The boxed EBX property did not contain " + std::string(value));
    };
    expect("Instance 1.Name = -42");

    put(610, (15 << 5) | (4 << 1), 2);
    put(data + target, 8, 4);
    put(data + target + 4, 2, 4);
    put(data + target + 8, 42, 4);
    put(data + target + 12, 43, 4);
    expect("Instance 1.Name[1] = 43");

    put(578, 2, 4); // Declared table extends beyond EBXX.
    expect("Instance 1.Name = 0x");
    put(field, 0, 4);
    expect("Instance 1.Name = null");
}

}  // namespace

int main(int argc, char** argv) {
    try {
        if (argc == 6 && std::string_view(argv[1]) == "--append-ebx") {
            auto project = reskate::modding::read_ebx_project(argv[2]);
            check(project.ok(), project.status().message);
            const auto inserted = project.value().edits.try_emplace(argv[4], reskate::modding::ProjectEdit{
                std::make_shared<const std::vector<char>>(read_bytes(argv[5])), {}});
            check(inserted.second, "Test fixture contains a duplicate EBX name.");
            const auto saved = reskate::modding::write_ebx_project(argv[3], project.value());
            check(saved.ok, saved.message);
            return 0;
        }
        check(argc == 3 || argc == 4, "Expected EBX fixture, output path, and optional reference project.");
        const auto output = std::filesystem::path(argv[2]);
        const auto payload = read_bytes(argv[1]);
        check(reskate::sdk::read_ebx_root_type(payload) == "EventTypeInfoAsset",
              "The root type name differed from the reference.");
        check(reskate::sdk::read_ebx_root_type(std::span(payload).first(payload.size() - 1)).empty(),
              "A truncated EBX supplied a root type name.");
        const auto installed = reskate::sdk::describe_ebx_properties(payload);
        check(installed.ok(), installed.status().message);
        check(installed.value().find("Instance 0 = EventTypeInfoAsset") != std::string::npos &&
              installed.value().find("Instance 0.Attributes[0] = instance at 0x68") != std::string::npos &&
              installed.value().find("Instance 1.Arguments[0].Value = \"true\"") != std::string::npos,
              "Embedded EBX reflection or instance values differed from the reference.");
        // The shipped EBXS form uses the same RIFF chunk layout as EBX.
        auto ebxs = payload;
        ebxs.at(11) = 'S';
        check(reskate::sdk::read_ebx_root_type(ebxs) == "EventTypeInfoAsset",
              "EBXS root type was not decoded.");
        const auto ebxs_properties = reskate::sdk::describe_ebx_properties(ebxs);
        check(ebxs_properties.ok() && ebxs_properties.value() == installed.value(),
              "EBXS properties differed from the equivalent EBX payload.");
        check_project_payload(output, ebxs);
        ebxs.at(11) = 'X';
        check(!reskate::sdk::inspect_ebx(ebxs), "An unknown RIFF form was accepted.");

        check_refl_names(payload, installed.value(), output);
        check_efix_guid_suffix(payload, installed.value(), output);
        auto edited_payload = payload;
        constexpr std::string_view original = "IsGlobalEvent";
        const auto argument = std::search(edited_payload.begin(), edited_payload.end(),
                                          original.begin(), original.end());
        check(argument != edited_payload.end(), "Missing the reference EBX argument string.");
        *argument = 'X';
        reskate::modding::EbxProject project;
        project.head = 625200;
        project.title = "Test EBX edits";
        project.author = "Test author";
        project.edits.emplace("test/asset", reskate::modding::ProjectEdit{
            std::make_shared<const std::vector<char>>(edited_payload), {"win32/test"}});
        const auto saved = reskate::modding::write_ebx_project(output, project);
        check(saved.ok, saved.message);
        const auto contents = read_bytes(output);
        const auto reopened = reskate::modding::read_ebx_project(output);
        check(reopened.ok(), reopened.status().message);
        const auto& replacement = reopened.value().edits.at("test/asset");
        check(reopened.value().head == project.head && reopened.value().title == project.title &&
              reopened.value().author == project.author && *replacement.bytes == edited_payload &&
              replacement.bundles == std::vector<std::string>{"win32/test"}, "Project round trip differed.");
        const auto edited = reskate::sdk::describe_ebx_properties(*replacement.bytes);
        check(edited.ok() && edited.value().find("Instance 1.Arguments[0].Name = \"XsGlobalEvent\"") != std::string::npos,
              "Reopened project replacement did not expose its edited EBX property.");
        check(!reskate::sdk::describe_ebx_properties(std::span(payload).first(payload.size() - 1)),
              "Truncated EBX was accepted for property inspection.");
        check_boxed_values(payload);

        constexpr char short_fixup[] = "RIFF\x18\0\0\0" "EBX\0" "EBXD\x02\0\0\0\0\0" "EFIX\x02\0\0\0\0\0";
        const std::span short_payload(short_fixup, sizeof(short_fixup) - 1);
        check(reskate::sdk::inspect_ebx(short_payload).ok() && !reskate::sdk::read_ebx_partition_guid(short_payload),
              "A short EFIX supplied a partition GUID.");
        project.edits.at("test/asset").bytes =
            std::make_shared<const std::vector<char>>(short_payload.begin(), short_payload.end());
        check(!reskate::modding::write_ebx_project(output, project), "Invalid replacement was saved.");
        check(read_bytes(output) == contents, "Failed save modified an existing project.");

        std::filesystem::resize_file(output, contents.size() - 1);
        check(!reskate::modding::read_ebx_project(output), "Truncated payload was accepted.");

        // The reference v1 reader omits the partition GUID and the five
        // bytes after the shared post-bundle list count in each resource.
        const std::string_view serialized(contents.data(), contents.size());
        constexpr std::string_view asset_name = "test/asset";
        constexpr std::string_view bundle = "win32/test";
        const auto name_offset = serialized.find(asset_name);
        const auto bundle_offset = serialized.find(bundle);
        check(name_offset != std::string_view::npos && bundle_offset != std::string_view::npos,
              "Could not locate the version 2 resource fields.");
        const auto guid = name_offset + asset_name.size() + 24;
        const auto v2_bundle_metadata = bundle_offset + bundle.size() + 4;
        check(guid + 16 <= bundle_offset && v2_bundle_metadata + 5 <= contents.size(),
              "Version 2 resource fields are out of bounds.");
        const auto partition = reskate::sdk::read_ebx_partition_guid(edited_payload);
        check(partition && std::ranges::equal(partition.value(), std::span(contents).subspan(guid, 16)),
              "Project wrote a different partition GUID from the payload.");
        {
            auto mismatched = contents;
            mismatched[guid] ^= 1;
            std::ofstream file(output, std::ios::binary | std::ios::trunc);
            file.exceptions(std::ios::failbit | std::ios::badbit);
            file.write(mismatched.data(), static_cast<std::streamsize>(mismatched.size()));
            file.close();
        }
        const auto mismatched = reskate::modding::read_ebx_project(output);
        check(!mismatched && mismatched.status().message == "Project partition GUID differs from the EBX payload.",
              "Project accepted a mismatched partition GUID.");
        auto legacy = contents;
        legacy[8] = 1;
        legacy.erase(legacy.begin() + v2_bundle_metadata, legacy.begin() + v2_bundle_metadata + 5);
        legacy.erase(legacy.begin() + guid, legacy.begin() + guid + 16);
        {
            std::ofstream file(output, std::ios::binary | std::ios::trunc);
            file.exceptions(std::ios::failbit | std::ios::badbit);
            file.write(legacy.data(), static_cast<std::streamsize>(legacy.size()));
            file.close();
        }
        const auto imported = reskate::modding::read_ebx_project(output);
        check(imported.ok(), imported.status().message);
        std::filesystem::resize_file(output, legacy.size() - 1);
        check(!reskate::modding::read_ebx_project(output), "Truncated v1 payload was accepted.");
        const auto upgraded = reskate::modding::write_ebx_project(output, imported.value());
        check(upgraded.ok, upgraded.message);
        check(read_bytes(output) == contents, "Version 1 import changed the version 2 representation.");

        for (const std::uint32_t version : {9, 12, 13, 17}) {
            std::ofstream file(output, std::ios::binary | std::ios::trunc);
            file.exceptions(std::ios::failbit | std::ios::badbit);
            const auto integer = [&](std::uint32_t value) {
                for (unsigned shift = 0; shift < 32; shift += 8) {
                    file.put(static_cast<char>((value >> shift) & 0xff));
                }
            };
            file.write("FROSTY\0\0", 8);
            integer(version);
            file << "Skate" << '\0';
            file.write(std::array<char, 16>{}.data(), 16); // Timestamps.
            integer(project.head);
            for (const auto* metadata : {&project.title, &project.author, &project.category,
                                         &project.version, &project.description}) {
                file << *metadata << '\0';
            }
            file.write(std::array<char, 40>{}.data(), 40); // Images and added-resource counts.
            integer(1);
            file << asset_name << '\0';
            integer(0); // Linked assets.
            const auto write_bundle_list = [&] {
                integer(1);
                file << bundle << '\0';
            };
            if (version >= 13) {
                write_bundle_list();
            }
            file.write("\1\0", 2); // Modified and non-transient.
            if (version >= 12) {
                file.put('\0'); // Empty user data.
            }
            if (version >= 13) {
                file.put('\0'); // No custom handler.
            } else {
                write_bundle_list();
            }
            integer(static_cast<std::uint32_t>(edited_payload.size()));
            file.write(edited_payload.data(), static_cast<std::streamsize>(edited_payload.size()));
            integer(0); // RES count.
            integer(0); // Chunk count.
            integer(1);
            file << "legacy" << '\0';
            integer(0); // Files in the default legacy handler.
            file.close();
            const auto frosty = reskate::modding::read_ebx_project(output);
            check(frosty.ok(), frosty.status().message);
            const auto migrated = reskate::modding::write_ebx_project(output, frosty.value());
            check(migrated.ok, migrated.message);
            check(read_bytes(output) == contents, "Frosty import changed the version 2 representation.");
        }

        auto mixed = reopened.value();
        auto& added_ebx = mixed.edits.at("test/asset");
        added_ebx.added = true;
        added_ebx.user_data = "test addition";
        constexpr auto chunk_name = "00000001-0000-0000-0000-000000000000";
        added_ebx.links = {chunk_name};
        const auto res_key = std::pair{reskate::modding::ProjectResourceKind::Res, std::string("test/asset")};
        const auto chunk_key = std::pair{reskate::modding::ProjectResourceKind::Chunk, std::string(chunk_name)};
        auto& res = mixed.other_resources[res_key];
        res.res_type = 0x6bde20ba;
        res.res_id = 0x26ae5c716bde20ba;
        res.res_metadata = {1, 2, 3};
        res.bytes = std::make_shared<const std::vector<char>>(std::initializer_list<char>{0, 42});
        auto& chunk = mixed.other_resources[chunk_key];
        chunk.added = true;
        chunk.chunk_metadata[0] = 1;
        chunk.chunk_metadata[16] = 17;
        chunk.first_mip = 0;
        chunk.superbundles = {"win32/items"};
        chunk.bytes = std::make_shared<const std::vector<char>>(std::initializer_list<char>{99});
        const auto saved_mixed = reskate::modding::write_ebx_project(output, mixed);
        check(saved_mixed.ok, saved_mixed.message);
        const auto mixed_bytes = read_bytes(output);
        const std::string_view mixed_wire(mixed_bytes.data(), mixed_bytes.size());
        check(mixed_wire.find("\xba\x20\xde\x6b\xba\x20\xde\x6b\x71\x5c\xae\x26"
                              "\x03\0\0\0\0\0\0\0\x01\x02\x03"sv) != mixed_wire.npos,
              "Studio project RES metadata must follow its 64-bit length.");
        const auto reopened_mixed = reskate::modding::read_ebx_project(output);
        check(reopened_mixed.ok(), reopened_mixed.status().message);
        const auto& restored = reopened_mixed.value();
        const auto& restored_ebx = restored.edits.at("test/asset");
        const auto& restored_res = restored.other_resources.at(res_key);
        const auto& restored_chunk = restored.other_resources.at(chunk_key);
        check(restored_ebx.added && restored_ebx.user_data == added_ebx.user_data &&
              restored_ebx.links == added_ebx.links, "Added EBX metadata differed.");
        check(restored_res.res_type == res.res_type && restored_res.res_id == res.res_id &&
              restored_res.res_metadata == res.res_metadata && *restored_res.bytes == *res.bytes,
              "RES metadata or payload differed.");
        check(restored_chunk.added && restored_chunk.first_mip == chunk.first_mip &&
              restored_chunk.chunk_metadata == chunk.chunk_metadata &&
              restored_chunk.superbundles == chunk.superbundles && *restored_chunk.bytes == *chunk.bytes,
              "Chunk metadata or payload differed.");
        const auto saved_again = reskate::modding::write_ebx_project(output, restored);
        check(saved_again.ok && read_bytes(output) == mixed_bytes, "Mixed project changed on second save.");
        auto mod_output = output;
        mod_output.replace_extension(".fbmod");
        auto game = output;
        game.replace_extension(".game");
        std::filesystem::create_directories(game / "Data");
        {
            // Minimal persistent-catalog layout with head 625200.
            constexpr auto fields = "\x01superBundles\0\x01\0"
                                    "\x08head\0\x30\x8a\x09\0"
                                    "\x13layeredInstallChunkFiles\0\0\0"sv;
            std::string layout(0x22c, '\0');
            layout.replace(0, 4, "\0\xd1\xce\x01"sv);
            layout.push_back('\x82');
            layout.push_back(static_cast<char>(fields.size()));
            layout.append(fields);
            std::ofstream file(game / "Data" / "layout.toc", std::ios::binary | std::ios::trunc);
            file.exceptions(std::ios::failbit | std::ios::badbit);
            file.write(layout.data(), static_cast<std::streamsize>(layout.size()));
        }
        const auto export_mixed = reskate::modding::export_ebx_fbmod(mod_output, game, restored);
        check(export_mixed.ok, export_mixed.message);
        const auto mod_bytes = read_bytes(mod_output);
        const std::string_view mod(mod_bytes.data(), mod_bytes.size());
        check(mod.starts_with("FROSTY\0\1\x06\0\0\0"sv), "Expected FBMOD v6.");
        check(mod.find("\x08\0\0\0\0test addition\0"sv) != mod.npos, "Missing added EBX metadata.");
        check(mod.find("\xba\x20\xde\x6b\xba\x20\xde\x6b\x71\x5c\xae\x26\x03\0\0\0\x01\x02\x03"sv) != mod.npos,
              "Missing RES type, ID, or metadata.");
        constexpr auto chunk_fields = "\x11\0\0\0" "\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0"
                                      "\0\0\0\0" "\x01\0\0\0\xdd\x4b\x3e\x1c"sv;
        check(mod.find(chunk_fields) != mod.npos, "Missing chunk range, first mip, or added-bundle hash.");
        check(mod.ends_with("\0\0\0\x02\0\x70\0\x02\0\x2a\0\0\0\x01\0\x70\0\x01\x63"sv),
              "RES or chunk CAS payload differed.");

        auto unsupported = restored;
        unsupported.other_resources.at(chunk_key).superbundles = {"win32/unknown"};
        const auto bad_export = reskate::modding::export_ebx_fbmod(mod_output, game, unsupported);
        check(!bad_export.ok && bad_export.message.find("win32/unknown") != std::string::npos,
              "Unknown chunk superbundle was accepted.");
        check(read_bytes(mod_output) == mod_bytes, "Failed mixed export modified an existing FBMOD.");

        auto second_mod = output;
        second_mod.replace_extension(".overlap.fbmod");
        const auto identical = reskate::modding::find_mod_overlaps({mod_output, mod_output});
        check(identical.ok() && identical.value().size() == 3, "Expected three shared resource targets.");
        for (const auto& overlap : identical.value()) {
            check(overlap.same_payload && overlap.same_metadata &&
                  overlap.mod_indices == std::vector<std::size_t>{0, 1} &&
                  overlap.default_resolution() == reskate::modding::ModOverlapResolution::Identical &&
                  overlap.winning_mod_index() == 1,
                  "Expected identical resources in input order.");
        }
        auto changed_metadata = restored;
        changed_metadata.edits.begin()->second.bundles.push_back("test/added_bundle");
        changed_metadata.other_resources.at(res_key).res_metadata.back() ^= 1;
        ++changed_metadata.other_resources.at(chunk_key).first_mip;
        const auto export_changed = reskate::modding::export_ebx_fbmod(second_mod, game, changed_metadata);
        check(export_changed.ok, export_changed.message);
        const auto metadata_only = reskate::modding::find_mod_overlaps({mod_output, second_mod});
        check(metadata_only.ok() && metadata_only.value().size() == 3, "Expected three shared resources.");
        for (const auto& overlap : metadata_only.value()) {
            check(overlap.same_payload && !overlap.same_metadata &&
                  overlap.default_resolution() == reskate::modding::ModOverlapResolution::LoadOrder &&
                  overlap.winning_mod_index() == 1,
                  "Expected identical payload with different resource metadata.");
        }
        {
            // Change a payload byte without updating the resource's declared digest.
            auto changed_bytes = mod_bytes;
            changed_bytes.back() ^= 1;
            std::ofstream file(second_mod, std::ios::binary | std::ios::trunc);
            file.exceptions(std::ios::failbit | std::ios::badbit);
            file.write(changed_bytes.data(), static_cast<std::streamsize>(changed_bytes.size()));
        }
        const auto different = reskate::modding::find_mod_overlaps({mod_output, second_mod, mod_output});
        check(different.ok() && different.value().size() == 3, "Expected three shared resources across three mods.");
        for (const auto& overlap : different.value()) {
            const bool is_chunk = overlap.kind == reskate::modding::ProjectResourceKind::Chunk;
            check(overlap.same_metadata && overlap.same_payload == !is_chunk &&
                  overlap.mod_indices == std::vector<std::size_t>{0, 1, 2} &&
                  overlap.default_resolution() == (is_chunk ? reskate::modding::ModOverlapResolution::LoadOrder
                                                            : reskate::modding::ModOverlapResolution::Identical) &&
                  overlap.winning_mod_index() == 2,
                  "Only the changed chunk should have different payload bytes.");
        }
        std::filesystem::resize_file(second_mod, mod_bytes.size() - 1);
        const auto truncated = reskate::modding::find_mod_overlaps({mod_output, second_mod});
        std::filesystem::remove(second_mod);
        check(!truncated.ok() && truncated.status().message.find("FBMOD input 2: Invalid FBMOD payload range") !=
              std::string::npos, "Truncated payload was accepted.");

        if (argc == 4) {
            const auto reference = reskate::modding::read_ebx_project(argv[3]);
            check(reference.ok(), reference.status().message);
            const auto round_trip = reskate::modding::write_ebx_project(output, reference.value());
            check(round_trip.ok, round_trip.message);
            const auto saved_reference = reskate::modding::read_ebx_project(output);
            check(saved_reference.ok(), saved_reference.status().message);
            const auto& expected = reference.value();
            const auto& actual = saved_reference.value();
            check(actual.head == expected.head && actual.title == expected.title &&
                  actual.author == expected.author && actual.category == expected.category &&
                  actual.version == expected.version && actual.description == expected.description &&
                  actual.edits.size() == expected.edits.size(), "Reference project metadata differed.");
            for (const auto& [name, edit] : expected.edits) {
                const auto& saved_edit = actual.edits.at(name);
                check(saved_edit.bundles == edit.bundles && *saved_edit.bytes == *edit.bytes,
                      "Reference replacement differed for " + name);
            }
            const auto reference_bytes = read_bytes(argv[3]);
            if (reference_bytes[8] == 2 && expected.edits.size() <= 1) {
                check(read_bytes(output) == reference_bytes, "Reference project bytes differed.");
            }
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
