#include "reskate/core/cli.hpp"
#include "reskate/sdk/ebx.hpp"
#include "reskate/sdk/sdk.hpp"
#include "reskate/studio/workspace.hpp"

#include <windows.h>
#include <shellapi.h>

#include <algorithm>
#include <exception>
#include <fstream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

int index_assets(const std::vector<std::string_view>& args, std::ostream& out, std::ostream& err) {
    const bool patch = args.size() == 2 && args.back() == "--patch";
    if (args.size() != 1 && !patch) {
        err << "usage: ReSkateStudio assets <game-root> [--patch]\n";
        return 2;
    }
    reskate::sdk::FrostbiteAssetManager manager;
    const auto status = manager.load(std::filesystem::path(std::u8string(args[0].begin(), args[0].end())), patch);
    if (!status) {
        err << "error: " << status.message << '\n';
        return 1;
    }
    const auto assets = manager.index_assets();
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
    const auto& [bytes, superbundle, bundle, encoded_size] = asset.value();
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
