#pragma once

#include <functional>
#include <iosfwd>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace reskate::core {

/// Dispatches CLI subcommands with exit-code and usage parity with `reskate_cli.exe`.
class CliDispatcher {
public:
    using Handler = std::function<int(const std::vector<std::string_view>& args,
                                      std::ostream& out,
                                      std::ostream& err)>;

    void register_command(std::string name, Handler handler);

    /// Runs the dispatcher on `args` (excluding argv[0]).
    /// Returns 0 on success, 1 on runtime error, 2 on usage/argument error.
    int dispatch(const std::vector<std::string_view>& args, std::ostream& out, std::ostream& err) const;

    static void print_usage(std::ostream& out);

private:
    std::unordered_map<std::string, Handler> handlers_;
};

}  // namespace reskate::core
