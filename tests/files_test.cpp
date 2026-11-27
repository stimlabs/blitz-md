#include "cli.hpp"
#include "files.hpp"
#include "test_runner.hpp"

#include <chrono>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <sstream>
#include <streambuf>
#include <system_error>
#include <vector>

namespace {

namespace fs = std::filesystem;
using blitz_md::discover_markdown_files;
using blitz_md::process_files;
using blitz_md::test::require;

class TempDirectory {
public:
    TempDirectory() {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        const auto prefix = fs::temp_directory_path() / ("blitz-md-" + std::to_string(stamp));
        for (unsigned attempt = 0;; ++attempt) {
            path = prefix;
            path += "-" + std::to_string(attempt);
            if (fs::create_directory(path)) {
                break;
            }
        }
    }

    ~TempDirectory() {
        std::error_code error;
        fs::remove_all(path, error);
    }

    TempDirectory(const TempDirectory&) = delete;
    TempDirectory& operator=(const TempDirectory&) = delete;

    fs::path path;
};

void put_file(const fs::path& path, std::string_view bytes = "original") {
    fs::create_directories(path.parent_path());
    std::ofstream stream(path, std::ios::binary);
    stream.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    stream.close();
    require(static_cast<bool>(stream), "could not create test file");
}

} // namespace

BLITZ_MD_TEST(discovery_scans_nested_and_ignored_markdown_files) {
    const TempDirectory temp;
    const auto nested = temp.path / "nested" / "ignored.md";
    const auto other = temp.path / "notes.txt";
    put_file(nested);
    put_file(other);
    put_file(temp.path / ".gitignore", "nested/\n");
    const fs::path arguments[]{temp.path, other};

    const auto result = discover_markdown_files(arguments);
    require(result.errors.empty(), "discovery should succeed");
    require(result.paths == std::vector{nested}, "only Markdown files should be selected");
}

BLITZ_MD_TEST(discovery_keeps_first_alias_and_orders_paths) {
    const TempDirectory temp;
    const auto target = temp.path / "z.md";
    const auto alias = temp.path / "a.md";
    const auto middle = temp.path / "m.md";
    put_file(target);
    put_file(middle);
    fs::create_symlink(target, alias);
    const fs::path arguments[]{target, middle, alias};
    const fs::path reversed[]{alias, middle, target};

    for (auto paths : {std::span{arguments}, std::span{reversed}}) {
        const auto result = discover_markdown_files(paths);
        require(result.errors.empty(), "discovery should succeed");
        require(result.paths == std::vector{alias, middle}, "paths should be unique and sorted");
    }
}

#ifndef _WIN32
BLITZ_MD_TEST(discovery_orders_original_path_spellings_with_repeated_separators) {
    const TempDirectory temp;
    const auto directory = temp.path / "docs";
    const auto target = directory / "z.md";
    const auto alias = directory / "b.md";
    const auto other = directory / "a.md";
    put_file(target);
    put_file(other);
    fs::create_symlink(target, alias);

    auto repeated_target = directory;
    repeated_target += "//z.md";
    const fs::path explicit_arguments[]{target, alias, other, repeated_target};
    const auto explicit_result = discover_markdown_files(explicit_arguments);
    require(explicit_result.errors.empty() && explicit_result.paths.size() == 2,
            "explicit aliases should be deduplicated");
    require(explicit_result.paths[0].native() == repeated_target.native() &&
                explicit_result.paths[1].native() == other.native(),
            "explicit files should be ordered by their original spellings");

    auto repeated_directory = temp.path;
    repeated_directory += "//docs";
    const fs::path scan_arguments[]{directory, repeated_directory};
    const auto scan_result = discover_markdown_files(scan_arguments);
    require(scan_result.errors.empty() && scan_result.paths.size() == 2,
            "the directory should be scanned once");
    require(scan_result.paths[0].native() == (repeated_directory / "a.md").native() &&
                scan_result.paths[1].native() == (repeated_directory / "b.md").native(),
            "the first directory prefix should preserve its repeated separators");
}
#endif

BLITZ_MD_TEST(discovery_follows_directory_aliases_and_stops_at_cycles) {
    const TempDirectory temp;
    const auto original = temp.path / "a";
    const auto alias = temp.path / "a-";
    put_file(original / "note.md");
    fs::create_directory_symlink(temp.path, original / "loop");
    fs::create_directory_symlink(original, alias);
    const fs::path arguments[]{temp.path};

    const auto result = discover_markdown_files(arguments);
    require(result.errors.empty(), "a cycle should not cause an error");
    require(result.paths == std::vector{alias / "note.md"}, "only the first directory alias should be scanned");
}

BLITZ_MD_TEST(missing_argument_prevents_all_processing) {
    const TempDirectory temp;
    const auto existing = temp.path / "existing.md";
    const auto missing = temp.path / "missing.md";
    put_file(existing);
    const fs::path arguments[]{existing, missing};

    const auto result = discover_markdown_files(arguments);
    require(result.paths.empty(), "no files should be available to read");
    require(result.errors.size() == 1 && result.errors.front().path == missing,
            "the missing argument should be reported");
}

BLITZ_MD_TEST(read_errors_are_reported_and_processing_continues) {
    const TempDirectory temp;
    const auto removed = temp.path / "a.md";
    const auto nul = temp.path / "b.md";
    const auto valid = temp.path / "c.md";
    put_file(removed);
    put_file(nul, std::string_view{"a\0b", 3});
    put_file(valid, "line\r\n");
    const fs::path arguments[]{temp.path};
    const auto discovery = discover_markdown_files(arguments);
    require(discovery.errors.empty(), "discovery should succeed");
    fs::remove(removed);

    std::vector<fs::path> processed;
    const auto result = process_files(discovery.paths, [&](const auto& path, auto content) {
        processed.push_back(path);
        require(content == "line\r\n", "reads should preserve original bytes");
        return std::string(content);
    });
    require(processed == std::vector{valid}, "processing should reach the readable file");
    require(result.written.empty(), "identical replacement bytes should not trigger a write");
    require(result.errors.size() == 2 && result.errors[0].path == removed &&
                result.errors[1].path == nul,
            "both invalid files should be reported");
}

BLITZ_MD_TEST(writing_through_a_symlink_preserves_the_link) {
    const TempDirectory temp;
    const auto target = temp.path / "target.md";
    const auto alias = temp.path / "alias.md";
    put_file(target);
    fs::create_symlink(target, alias);
    const fs::path paths[]{alias};

    const auto result = process_files(paths, [](const auto&, auto) { return std::string("new\n"); });
    require(result.errors.empty() && result.written == std::vector{alias}, "the alias should be reported");
    require(fs::is_symlink(alias), "the symlink should remain in place");
    std::ifstream stream(target, std::ios::binary);
    const std::string bytes{std::istreambuf_iterator<char>{stream}, std::istreambuf_iterator<char>{}};
    require(bytes == "new\n", "the target should contain exactly the replacement bytes");
}

BLITZ_MD_TEST(write_errors_are_reported_and_processing_continues) {
    const TempDirectory temp;
    const auto blocked = temp.path / "blocked.md";
    const auto valid = temp.path / "valid.md";
    put_file(blocked);
    put_file(valid);
    const fs::path paths[]{blocked, valid};

    const auto result = process_files(paths, [&](const auto& path, auto) {
        if (path == blocked) {
            fs::remove(path);
            fs::create_directory(path);
        }
        return std::string{};
    });
    require(result.errors.size() == 1 && result.errors.front().path == blocked,
            "the write failure should be reported");
    require(result.written == std::vector{valid} && fs::file_size(valid) == 0,
            "processing should continue and support writing empty content");
}

namespace {

std::string format_stub(std::string_view input) {
    return input == "pending" ? "formatted\n" : std::string(input);
}

class FlushFailingBuffer : public std::stringbuf {
    int sync() override { return -1; }
};

struct CliResult {
    int code;
    std::string output;
    std::string errors;
};

CliResult invoke_cli(std::initializer_list<const char*> arguments,
                     const blitz_md::Formatter& format = format_stub) {
    std::ostringstream output;
    std::ostringstream errors;
    const auto code = blitz_md::run_cli({arguments.begin(), arguments.size()}, output, errors, format);
    return {code, output.str(), errors.str()};
}

class WorkingDirectory {
public:
    explicit WorkingDirectory(const fs::path& path) : previous_(fs::current_path()) {
        fs::current_path(path);
    }

    ~WorkingDirectory() {
        std::error_code error;
        fs::current_path(previous_, error);
    }

    WorkingDirectory(const WorkingDirectory&) = delete;
    WorkingDirectory& operator=(const WorkingDirectory&) = delete;

private:
    const fs::path previous_;
};

} // namespace

BLITZ_MD_TEST(cli_is_quiet_for_clean_or_empty_scans) {
    const TempDirectory temp;
    const WorkingDirectory cwd(temp.path);
    put_file(temp.path / "ignored.txt", "pending");

    const auto empty = invoke_cli({"--check", "."});
    require(empty.code == 0 && empty.output.empty() && empty.errors.empty(),
            "a scan without Markdown should succeed quietly");

    put_file(temp.path / "clean.md", "formatted\n");
    for (const auto mode : {"--check", "--write"}) {
        std::vector<std::string> inputs;
        const auto clean = invoke_cli({mode, "."}, [&](std::string_view input) {
            inputs.emplace_back(input);
            return format_stub(input);
        });
        require(inputs == std::vector<std::string>{"formatted\n"},
                "the formatter should receive the clean Markdown file exactly once in each mode");
        require(clean.code == 0 && clean.output.empty() && clean.errors.empty(),
                "already formatted files should be silent");
    }
}

BLITZ_MD_TEST(cli_checks_then_writes_a_pending_change) {
    const TempDirectory temp;
    const WorkingDirectory cwd(temp.path);
    put_file(temp.path / "note.md", "pending  \n");
    const auto format = [](std::string_view) { return std::string("formatted\n"); };

    const auto check = invoke_cli({"note.md", "--check"}, format);
    require(check.code == 2 && check.output == "note.md\n" && check.errors.empty(),
            "check should report the pending change");
    {
        std::ifstream stream("note.md", std::ios::binary);
        const std::string bytes{std::istreambuf_iterator<char>{stream}, std::istreambuf_iterator<char>{}};
        require(bytes == "pending  \n", "check should leave the pending file unchanged");
    }

    const auto write = invoke_cli({"--write", "note.md"}, format);
    require(write.code == 0 && write.output == "note.md\n" && write.errors.empty(),
            "write should report a successful rewrite");
    std::ifstream stream("note.md", std::ios::binary);
    const std::string bytes{std::istreambuf_iterator<char>{stream}, std::istreambuf_iterator<char>{}};
    require(bytes == "formatted\n", "write should save the exact replacement bytes");
}

BLITZ_MD_TEST(cli_reports_stdout_failures_in_both_modes) {
    const TempDirectory temp;
    const WorkingDirectory cwd(temp.path);
    put_file(temp.path / "note.md", "pending");

    for (const auto mode : {"--check", "--write"}) {
        const char* arguments[]{mode, "note.md"};
        FlushFailingBuffer buffer;
        std::ostream output(&buffer);
        std::ostringstream errors;

        const auto code = blitz_md::run_cli(arguments, output, errors, format_stub);
        require(buffer.str() == "note.md\n", "the report should reach the buffer before flushing");
        require(code == 1 && errors.str() == "blitz-md: could not write to stdout\n",
                "a stdout flush failure should be reported and return exit code 1");
    }
}

BLITZ_MD_TEST(cli_read_error_takes_precedence_over_pending_changes) {
    const TempDirectory temp;
    const WorkingDirectory cwd(temp.path);
    put_file(temp.path / "a.md", "pending");
    put_file(temp.path / "b.md", "pending");
    put_file(temp.path / "c.md", "pending");
    int calls = 0;

    const auto check = invoke_cli({"--check", "c.md", "b.md", "a.md"}, [&](auto input) {
        if (++calls == 1) {
            fs::remove("b.md");
        }
        return format_stub(input);
    });
    require(check.code == 1 && check.output == "a.md\nc.md\n",
            "an I/O failure should take precedence and other files should still be checked");
    require(check.errors == "b.md: could not open file for reading\n",
            "read errors should include the path and message");
}

BLITZ_MD_TEST(cli_rejects_invalid_arguments_before_processing) {
    const TempDirectory temp;
    const WorkingDirectory cwd(temp.path);
    put_file(temp.path / "note.md", "pending");
    const auto unexpected_format = [](std::string_view) {
        require(false, "usage errors should prevent formatting");
        return std::string{};
    };
    const std::initializer_list<const char*> cases[]{
        {"--check", "note.md", "--write"},
        {"note.md"},
        {"--check", "note.md", "--unknown"},
        {"--check", "--check", "note.md"},
    };

    for (const auto arguments : cases) {
        const auto result = invoke_cli(arguments, unexpected_format);
        require(result.code == 1 && result.output.empty() && result.errors.starts_with("blitz-md: "),
                "invalid modes or options should produce a usage error");
    }
}

BLITZ_MD_TEST(cli_reports_missing_paths_before_processing) {
    const TempDirectory temp;
    const WorkingDirectory cwd(temp.path);
    put_file(temp.path / "note.md", "pending");

    const auto result = invoke_cli({"--check", "note.md", "missing.md"}, [](std::string_view) {
        require(false, "a missing path should prevent formatting");
        return std::string{};
    });
    require(result.code == 1 && result.output.empty() && result.errors.starts_with("missing.md: "),
            "a missing path should be reported on stderr");
}

BLITZ_MD_TEST(cli_reports_only_successful_rewrites_when_a_write_fails) {
    const TempDirectory temp;
    const WorkingDirectory cwd(temp.path);
    put_file(temp.path / "a.md", "pending");
    put_file(temp.path / "b.md", "pending");
    put_file(temp.path / "c.md", "pending");
    int calls = 0;

    const auto result = invoke_cli({"--write", "a.md", "b.md", "c.md"}, [&](auto input) {
        if (++calls == 1) {
            fs::remove("a.md");
            fs::create_directory("a.md");
        }
        return format_stub(input);
    });
    require(result.code == 1 && result.output == "b.md\nc.md\n",
            "write should report both successful rewrites even when another write fails");
    require(result.errors == "a.md: could not open file for writing\n",
            "write errors should include the path and message");
}

BLITZ_MD_TEST(cli_treats_dash_prefixed_paths_literally_after_separator) {
    const TempDirectory temp;
    const WorkingDirectory cwd(temp.path);
    put_file(temp.path / "-note.md", "pending");

    const auto check = invoke_cli({"--check", "--", "-note.md"});
    require(check.code == 2 && check.output == "-note.md\n" && check.errors.empty(),
            "a dash-prefixed path after the separator should be checked");
}

BLITZ_MD_TEST(cli_scans_the_current_directory_when_no_path_is_given) {
    const TempDirectory temp;
    const WorkingDirectory cwd(temp.path);
    put_file(temp.path / "nested" / "note.md", "pending");

    const auto check = invoke_cli({"--check"});
    const auto expected = (fs::path(".") / "nested" / "note.md").string() + "\n";
    require(check.code == 2 && check.output == expected && check.errors.empty(),
            "the current directory should be scanned recursively by default");
}
