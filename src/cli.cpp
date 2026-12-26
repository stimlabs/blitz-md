#include "cli.hpp"
#include "files.hpp"
#include "formatting/byte_output.hpp"

#include <filesystem>
#include <optional>
#include <ostream>
#include <vector>

namespace blitz_md {

namespace {

constexpr auto mode_error = "blitz-md: expected exactly one of --check and --write\n";

// In --check, a changed file is one that needs formatting.
enum class FileResult { unchanged, changed, failed };

void report_error(std::ostream& errors, const std::filesystem::path& path,
                  std::string_view message) {
    errors << path.string() << ": " << message << '\n';
}

FileResult fail(std::ostream& errors, const std::filesystem::path& path,
                std::string_view message) {
    report_error(errors, path, message);
    return FileResult::failed;
}

// Compares the file with its formatted bytes as they are produced.
FileResult check_file(const std::filesystem::path& path, const Formatter& format,
                      std::ostream& errors) {
    std::string content;
    if (const auto error = read_file(path, content)) {
        return fail(errors, path, *error);
    }
    CompareOutput comparison(content);
    if (const auto error = format(content, comparison)) {
        return fail(errors, path, *error);
    }
    return comparison.matches() ? FileResult::unchanged : FileResult::changed;
}

// Writes the formatted bytes to the file only if they differ from its content.
FileResult rewrite_file(const std::filesystem::path& path, const Formatter& format,
                        std::ostream& errors) {
    std::string content;
    if (const auto error = read_file(path, content)) {
        return fail(errors, path, *error);
    }
    BufferOutput formatted;
    if (const auto error = format(content, formatted)) {
        return fail(errors, path, *error);
    }
    if (formatted.bytes() == content) {
        return FileResult::unchanged;
    }
    if (const auto error = write_file(path, formatted.bytes())) {
        return fail(errors, path, *error);
    }
    return FileResult::changed;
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
    for (const auto& error : discovery.errors) {
        report_error(errors, error.path, error.message);
    }

    const auto process_file = *mode == Mode::check ? check_file : rewrite_file;
    bool failed = !discovery.errors.empty();
    bool changed = false;
    for (const auto& path : discovery.paths) {
        switch (process_file(path, format, errors)) {
        case FileResult::unchanged:
            break;
        case FileResult::changed:
            output << path.string() << '\n';
            changed = true;
            break;
        case FileResult::failed:
            failed = true;
            break;
        }
    }
    output.flush();
    if (!output) {
        errors << "blitz-md: could not write to stdout\n";
        return 1;
    }
    if (failed) {
        return 1;
    }
    return *mode == Mode::check && changed ? 2 : 0;
}

} // namespace blitz_md
