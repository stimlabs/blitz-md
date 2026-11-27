#include "cli.hpp"
#include "files.hpp"

#include <filesystem>
#include <optional>
#include <ostream>
#include <vector>

namespace blitz_md {

namespace {

constexpr auto mode_error = "blitz-md: expected exactly one of --check and --write\n";

void report_errors(std::ostream& output, const std::vector<FileError>& errors) {
    for (const auto& error : errors) {
        output << error.path.string() << ": " << error.message << '\n';
    }
}

} // namespace

int run_cli(std::span<const char* const> arguments, std::ostream& output,
            std::ostream& errors, const Formatter& format) {
    enum class Mode { check, write };
    std::optional<Mode> mode;
    bool parse_options = true;
    std::vector<std::filesystem::path> paths;
    for (const std::string_view argument : arguments) {
        if (!parse_options || !argument.starts_with('-')) {
            paths.emplace_back(argument);
        } else if (argument == "--") {
            parse_options = false;
        } else if (argument == "--check" || argument == "--write") {
            if (mode) {
                errors << mode_error;
                return 1;
            }
            mode = argument == "--check" ? Mode::check : Mode::write;
        } else {
            errors << "blitz-md: unknown option " << argument << '\n';
            return 1;
        }
    }
    if (!mode) {
        errors << mode_error;
        return 1;
    }

    const auto discovery = discover_markdown_files(paths);
    report_errors(errors, discovery.errors);

    bool needs_formatting = false;
    const auto processing = process_files(
        discovery.paths, [&](const auto& path, auto input) -> std::optional<std::string> {
            auto formatted = format(input);
            if (*mode == Mode::write) {
                return formatted;
            }
            if (formatted != input) {
                output << path.string() << '\n';
                needs_formatting = true;
            }
            return std::nullopt;
        });
    for (const auto& path : processing.written) {
        output << path.string() << '\n';
    }
    report_errors(errors, processing.errors);
    output.flush();
    if (!output) {
        errors << "blitz-md: could not write to stdout\n";
        return 1;
    }
    if (!discovery.errors.empty() || !processing.errors.empty()) {
        return 1;
    }
    return needs_formatting ? 2 : 0;
}

} // namespace blitz_md
