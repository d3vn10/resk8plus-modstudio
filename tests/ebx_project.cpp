#include "reskate/modding/project.hpp"
#include "reskate/sdk/ebx.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string_view>

namespace {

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

        check(reskate::modding::validate_ebx_replacement(edited_payload).ok,
              "A valid replacement could not be imported.");
        // Valid RIFF framing, but not enough EFIX data to hold a partition GUID.
        constexpr char short_fixup[] =
            "RIFF\x18\0\0\0" "EBX\0"
            "EBXD\x02\0\0\0" "ab"
            "EFIX\x02\0\0\0" "cd";
        const auto invalid = std::span(short_fixup).first(sizeof(short_fixup) - 1);
        check(reskate::sdk::inspect_ebx(invalid).ok(), "Bad framing in the short-fixup fixture.");
        check(!reskate::modding::validate_ebx_replacement(invalid),
              "Import accepted an EBX without a complete partition GUID.");
        project.edits.at("test/asset").bytes =
            std::make_shared<const std::vector<char>>(invalid.begin(), invalid.end());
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
