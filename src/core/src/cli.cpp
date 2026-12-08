#include "reskate/core/cli.hpp"

#include <ostream>

namespace reskate::core {

void CliDispatcher::register_command(std::string name, Handler handler) {
    handlers_.insert_or_assign(std::move(name), std::move(handler));
}

int CliDispatcher::dispatch(const std::vector<std::string_view>& args,
                            std::ostream& out,
                            std::ostream& err) const {
    if (args.empty() || args[0] == "--help" || args[0] == "-h") {
        print_usage(out);
        return 2;
    }

    const std::string cmd(args[0]);
    const auto it = handlers_.find(cmd);
    if (it == handlers_.end()) {
        err << "unknown command: " << cmd << '\n';
        print_usage(out);
        return 2;
    }

    std::vector<std::string_view> sub_args(args.begin() + 1, args.end());
    try {
        return it->second(sub_args, out, err);
    } catch (const std::exception& ex) {
        err << "error: " << ex.what() << '\n';
        return 1;
    }
}

void CliDispatcher::print_usage(std::ostream& out) {
    out << "usage: ReSkateStudio --help\n"
        << "  ReSkateStudio assets <game-root|Skate.exe> [--patch] [--types]\n"
        << "  ReSkateStudio asset-cache list|clear\n"
        << "  ReSkateStudio asset-cache status <game-root|Skate.exe> [--patch]\n"
        << "  ReSkateStudio ebx <game-root> <asset> [--patch]\n"
        << "  ReSkateStudio ebx-values <game-root> <asset> [--patch]\n"
        << "  ReSkateStudio res-info <game-root> <asset> [--patch]\n"
        << "  ReSkateStudio mesh-info <game-root> <asset> [lod] [--ebx] [--patch]\n"
        << "  ReSkateStudio read <game-root> <ebx|res|chunk> <name> [--patch]\n"
        << "  ReSkateStudio extract <game-root> <ebx|res|chunk> <name> <output> [--patch]\n"
        << "  ReSkateStudio export-fbmod <game-root> <input.fbproject> <output.fbmod>\n"
        << "  ReSkateStudio initfs-info <game-root> [--list]\n"
        << "  ReSkateStudio initfs-replace <game-root> <entry> <input> <output> [<entry> <input> ...]\n"
        << "  ReSkateStudio initfs-stage <game-root> <staging-root> <entry> <input> [<entry> <input> ...]\n"
        << "  ReSkateStudio initfs-project-set <input.fbproject> <output.fbproject> <entry> <input> [<entry> <input> ...]\n"
        << "  ReSkateStudio initfs-stage-project <game-root> <staging-root> <input.fbproject>\n"
        << "  ReSkateStudio deploy-mod <game-root> <staging-root> <mod-folder>\n"
        << "  ReSkateStudio mod-overlaps [--show-resolution] <first.fbmod> <second.fbmod> [more.fbmod ...]\n"
        << "Reference command surface (implementation pending):\n"
        << "  ReSkateStudio <audio|webm|lua|compile-mod|native-costume-info|"
           "native-costume-donors|native-costume-build|project-info|fbmod-info|"
           "layout|layout-cas|layout-roundtrip|patch-audit|validate|find-name|"
           "find-type|ebx-roundtrip|donors|ebx-author|toc-stock|textures|meshes|"
           "cosmetics|cosmetic-audit|levels|level-preview|video|mesh-author|tangents|schema|"
           "cas|map|shadow-profiles|compile-map> <path> [arguments]\n"
        << "Animation commands:\n"
        << "  animation-info <game-root> <clip> [--project <file.fbproject>]\n"
        << "  animation-export <game-root> <clip> <output.fbx> [--project <file.fbproject>]\n"
        << "  animation-import <game-root> <clip> <input.fbx> <output.fbproject|output.fbmod> "
           "[--take N] [--project <file.fbproject>]\n"
        << "  fbx-animation-info <file.fbx>\n";
}

}  // namespace reskate::core
