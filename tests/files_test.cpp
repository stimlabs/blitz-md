#include "cli.hpp"
#include "files.hpp"
#include "format.hpp"
#include "test_runner.hpp"

#include <chrono>
#include <fstream>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <sstream>
#include <streambuf>
#include <system_error>
#include <utility>
#include <vector>

namespace {

namespace fs = std::filesystem;
using blitz_md::discover_markdown_files;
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

std::string read_bytes(const fs::path& path) {
    std::ifstream stream(path, std::ios::binary);
    require(static_cast<bool>(stream), "could not open test file");
    return {std::istreambuf_iterator<char>{stream}, std::istreambuf_iterator<char>{}};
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

BLITZ_MD_TEST(files_are_read_and_written_byte_for_byte) {
    const TempDirectory temp;
    const auto file = temp.path / "note.md";
    constexpr std::string_view bytes{"a\r\n\0b\n", 6};

    require(!blitz_md::write_file(file, bytes), "writing should succeed");
    require(read_bytes(file) == bytes, "writes should preserve all bytes");

    std::string content = "previous";
    require(!blitz_md::read_file(file, content), "reading should succeed");
    require(content == bytes, "reads should replace the content with the exact bytes");
}

BLITZ_MD_TEST(files_that_cannot_be_opened_are_errors) {
    const TempDirectory temp;
    std::string content;
    require(blitz_md::read_file(temp.path / "missing.md", content) == "could not open file for reading",
            "reading a missing file should fail");
    require(blitz_md::write_file(temp.path, "a") == "could not open file for writing",
            "writing to a directory should fail");
}

BLITZ_MD_TEST(writing_through_a_symlink_preserves_the_link) {
    const TempDirectory temp;
    const auto target = temp.path / "target.md";
    const auto alias = temp.path / "alias.md";
    put_file(target);
    fs::create_symlink(target, alias);

    require(!blitz_md::write_file(alias, "new\n"), "writing should succeed");
    require(fs::is_symlink(alias), "the symlink should remain in place");
    require(read_bytes(target) == "new\n", "the target should contain exactly the written bytes");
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

using FormatStub = std::function<std::string(std::string_view)>;

// Adapts a stub that returns the formatted bytes to the formatter interface.
blitz_md::Formatter stub_formatter(FormatStub stub) {
    return [stub = std::move(stub)](std::string_view input, blitz_md::ByteOutput& output) {
        output.write(stub(input));
        return std::optional<std::string>{};
    };
}

CliResult invoke_formatter(std::initializer_list<const char*> arguments,
                           const blitz_md::Formatter& format) {
    std::ostringstream output;
    std::ostringstream errors;
    const auto code = blitz_md::run_cli({arguments.begin(), arguments.size()}, output, errors, format);
    return {code, output.str(), errors.str()};
}

CliResult invoke_cli(std::initializer_list<const char*> arguments,
                     const FormatStub& format = format_stub) {
    return invoke_formatter(arguments, stub_formatter(format));
}

// Runs the CLI with the formatter that the executable uses.
CliResult invoke_blitz_md(std::initializer_list<const char*> arguments) {
    return invoke_formatter(arguments, blitz_md::format_markdown);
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

        const auto code = blitz_md::run_cli(arguments, output, errors, stub_formatter(format_stub));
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

BLITZ_MD_TEST(cli_formats_explicit_files_directories_and_the_working_directory) {
    constexpr std::string_view source = "Title\n===\n* _a_\n* b\n";
    constexpr std::string_view formatted = "# Title\n\n- *a*\n- b\n";
    const auto scanned = (fs::path(".") / "docs" / "nested" / "note.md").string();
    const auto direct = (fs::path("docs") / "nested" / "note.md").string();
    // An empty path stands for passing no path.
    const std::pair<std::string, std::string> cases[]{{direct, direct}, {"docs", direct}, {"", scanned}};

    for (const auto& [argument, reported] : cases) {
        const TempDirectory temp;
        const WorkingDirectory cwd(temp.path);
        put_file(temp.path / direct, source);
        const auto invoke = [&](const char* mode) {
            return argument.empty() ? invoke_blitz_md({mode}) : invoke_blitz_md({mode, argument.c_str()});
        };

        const auto pending = invoke("--check");
        require(pending.code == 2 && pending.output == reported + "\n" && pending.errors.empty(),
                "check should report the unformatted file");
        require(read_bytes(direct) == source, "check should leave the file unchanged");

        const auto write = invoke("--write");
        require(write.code == 0 && write.output == reported + "\n" && write.errors.empty(),
                "write should report the rewritten file");
        require(read_bytes(direct) == formatted, "write should save the formatted bytes");

        for (const auto mode : {"--check", "--write"}) {
            const auto clean = invoke(mode);
            require(clean.code == 0 && clean.output.empty() && clean.errors.empty(),
                    "the formatted file should be silent in both modes");
        }
    }
}

BLITZ_MD_TEST(cli_formatting_error_takes_precedence_over_pending_changes) {
    const TempDirectory temp;
    const WorkingDirectory cwd(temp.path);
    constexpr std::string_view invalid{"* a\0b\n", 6};
    put_file(temp.path / "a.md", "* a\n");
    put_file(temp.path / "b.md", invalid);
    put_file(temp.path / "c.md", "* c\n");

    for (const auto mode : {"--check", "--write"}) {
        const auto result = invoke_blitz_md({mode, "a.md", "b.md", "c.md"});
        require(result.code == 1 && result.output == "a.md\nc.md\n",
                "a formatting error should take precedence and other files should still be processed");
        require(result.errors == "b.md: input contains a NUL byte\n",
                "formatting errors should include the path and message");
        require(read_bytes("b.md") == invalid, "a file with an error should stay unchanged");
    }
    require(read_bytes("a.md") == "- a\n" && read_bytes("c.md") == "- c\n",
            "write should format the files around the one with an error");
}

// These sources differ from their formatted bytes only at the start or end.
BLITZ_MD_TEST(cli_formats_the_start_and_end_of_files) {
    const TempDirectory temp;
    const WorkingDirectory cwd(temp.path);
    const std::pair<std::string_view, std::string_view> cases[]{
        {"\xEF\xBB\xBF# a\n", "# a\n"},
        {"\n# a\n", "# a\n"},
        {"# a\n\n\n", "# a\n"},
        {"# a", "# a\n"},
        {" \n\t\n", ""},
    };
    for (const auto& [source, formatted] : cases) {
        put_file(temp.path / "note.md", source);
        require(invoke_blitz_md({"--check", "note.md"}).code == 2, "the file should need formatting");
        require(invoke_blitz_md({"--write", "note.md"}).code == 0, "write should succeed");
        require(read_bytes("note.md") == formatted, "write should save the formatted bytes");
        require(invoke_blitz_md({"--check", "note.md"}).code == 0, "the file should be formatted");
    }

    put_file(temp.path / "note.md", "");
    const auto empty = invoke_blitz_md({"--check", "note.md"});
    require(empty.code == 0 && empty.output.empty(), "an empty file should be formatted");
}

namespace {

using Paths = std::vector<fs::path>;

blitz_md::FileDiscovery discover_excluding(std::initializer_list<fs::path> arguments,
                                           std::initializer_list<std::string> exclusions) {
    return discover_markdown_files(std::span{arguments.begin(), arguments.size()},
                                   std::span{exclusions.begin(), exclusions.size()});
}

void require_discovery(const blitz_md::FileDiscovery& result, const Paths& expected,
                       std::string_view message) {
    if (!result.errors.empty()) {
        blitz_md::test::add_failure_context(result.errors.front().path.string() + ": " +
                                            result.errors.front().message);
    }
    if (result.paths != expected) {
        std::string found = "found:";
        for (const auto& path : result.paths) {
            found += " " + path.string();
        }
        blitz_md::test::add_failure_context(found);
    }
    require(result.errors.empty() && result.paths == expected, message);
}

} // namespace

BLITZ_MD_TEST(discovery_excludes_names_and_name_patterns_at_any_depth) {
    const TempDirectory temp;
    const WorkingDirectory cwd(temp.path);
    for (const auto* file : {"a.md", ".venv/x.md", "sub/node_modules/deep/y.md", "sub/z.md", "my folder/w.md",
                             "sub/my folder.md", "build-3/q.md", "build-3.md", "sub/build-x.md", "build.md"}) {
        put_file(temp.path / file);
    }
    const fs::path here{"."};

    const auto result = discover_excluding({"."}, {".venv", "node_modules", "my folder", "build-*"});
    require_discovery(result, {here / "a.md", here / "build.md", here / "sub" / "my folder.md", here / "sub" / "z.md"},
                      "names and name patterns should exclude files and directories at any depth");

    require_discovery(discover_excluding({"."}, {}),
                      discover_markdown_files(std::span{&here, 1}).paths,
                      "without exclusions, discovery should find the same files as before");
}

BLITZ_MD_TEST(discovery_excludes_paths_relative_to_the_current_directory) {
    const TempDirectory temp;
    const WorkingDirectory cwd(temp.path);
    put_file(temp.path / "node_modules/a.md");
    put_file(temp.path / "sub/node_modules/b.md");
    put_file(temp.path / "docs/generated/c.md");
    put_file(temp.path / "docs/api/v1/generated/d.md");
    put_file(temp.path / "docs/e.md");
    const auto absolute = fs::current_path();

    for (const auto& exclusion : {std::string("./node_modules"), std::string("node_modules/"),
                                  (absolute / "node_modules").string(), std::string("sub/../node_modules")}) {
        require_discovery(discover_excluding({"node_modules", "sub"}, {exclusion}),
                          {fs::path("sub") / "node_modules" / "b.md"},
                          "a relative path should exclude only the directory in the current directory");
        require_discovery(discover_excluding({absolute / "node_modules", absolute / "sub"}, {exclusion}),
                          {absolute / "sub" / "node_modules" / "b.md"},
                          "relative and absolute paths should exclude the same files");
    }

    require_discovery(discover_excluding({"docs"}, {"docs/**/generated"}), {fs::path("docs") / "e.md"},
                      "a path pattern should match directories at any depth below its literal part");
    require_discovery(discover_excluding({"docs"}, {"generated/c.md"}),
                      {fs::path("docs") / "api" / "v1" / "generated" / "d.md", fs::path("docs") / "e.md",
                       fs::path("docs") / "generated" / "c.md"},
                      "a path should be relative to the current directory, not to the scanned path");
}

BLITZ_MD_TEST(discovery_name_exclusions_skip_the_current_directory_and_its_parents) {
    const TempDirectory temp;
    const auto project = temp.path / "build-1" / "project";
    put_file(project / "a.md");
    put_file(project / "build-2" / "b.md");
    put_file(temp.path / "build-1" / "other" / "c.md");
    const WorkingDirectory cwd(project);
    const auto absolute = fs::current_path();

    require_discovery(discover_excluding({"."}, {"build-*"}), {fs::path(".") / "a.md"},
                      "a relative input path should skip build-2 but not its parent build-1");
    require_discovery(discover_excluding({absolute}, {"build-*"}), {absolute / "a.md"},
                      "an absolute input path should skip build-2 but not its parent build-1");
    require_discovery(discover_excluding({"../other"}, {"build-*"}), {fs::path("..") / "other" / "c.md"},
                      "a sibling of the current directory should not be excluded by a parent's name");
}

BLITZ_MD_TEST(discovery_name_exclusions_apply_outside_the_current_directory) {
    const TempDirectory temp;
    put_file(temp.path / "app" / "node_modules" / "a.md");
    put_file(temp.path / "app" / "b.md");
    fs::create_directory(temp.path / "work");
    const WorkingDirectory cwd(temp.path / "work");

    require_discovery(discover_excluding({temp.path / "app"}, {"node_modules"}), {temp.path / "app" / "b.md"},
                      "a name should match directories in input paths outside the current directory");
    require_discovery(discover_excluding({"../app"}, {"node_modules"}), {fs::path("../app") / "b.md"},
                      "a name should match directories in relative input paths outside the current directory");
}

BLITZ_MD_TEST(discovery_excludes_input_paths_and_ignores_missing_exclusions) {
    const TempDirectory temp;
    const WorkingDirectory cwd(temp.path);
    put_file(temp.path / "node_modules/a.md");
    put_file(temp.path / "note.md");

    require_discovery(discover_excluding({"node_modules/a.md", "node_modules", "note.md"}, {"node_modules"}),
                      {"note.md"}, "input paths inside excluded directories should not be processed");
    require_discovery(discover_excluding({"note.md"}, {"note.md"}), {},
                      "an input path that matches an exclusion should not be processed");
    require_discovery(discover_excluding({"note.md"}, {"missing", "./missing/dir", "/missing-blitz-md/*", ""}),
                      {"note.md"}, "missing exclusions should match nothing and cause no error");
}

#ifndef _WIN32
BLITZ_MD_TEST(discovery_does_not_scan_excluded_directories) {
    const TempDirectory temp;
    const WorkingDirectory cwd(temp.path);
    put_file(temp.path / "note.md");
    put_file(temp.path / "node_modules/private/a.md");
    put_file(temp.path / "locked/b.md");
    fs::permissions("node_modules/private", fs::perms::none);
    fs::permissions("locked", fs::perms::none);

    const auto unrestricted = discover_excluding({"."}, {});
    const auto result = discover_excluding({"."}, {"node_modules", "./locked"});
    fs::permissions("node_modules/private", fs::perms::owner_all);
    fs::permissions("locked", fs::perms::owner_all);

    // Privileged users can read the directories anyway, so only check the error when it occurs.
    require(unrestricted.errors.size() == 2 || unrestricted.errors.empty(),
            "the scan without exclusions should fail on both unreadable directories, if any");
    require_discovery(result, {fs::path(".") / "note.md"}, "unreadable excluded directories should not be scanned");
}

BLITZ_MD_TEST(discovery_exclusions_follow_symlinks) {
    const TempDirectory temp;
    const WorkingDirectory cwd(temp.path);
    put_file(temp.path / "vendor/a.md");
    put_file(temp.path / "node_modules/x.md");
    put_file(temp.path / "note.md");
    fs::create_directory_symlink("vendor", "deps");
    fs::create_directory_symlink("vendor", "alias");
    fs::create_symlink(temp.path / "node_modules" / "x.md", "link.md");
    const fs::path here{"."};

    require_discovery(discover_excluding({"."}, {"vendor", "node_modules"}), {here / "note.md"},
                      "a symlink should be skipped when its target matches");
    require_discovery(discover_excluding({"."}, {"./deps"}), {here / "link.md", here / "note.md"},
                      "excluding a symlink by path should also exclude its target");
    require_discovery(discover_excluding({"."}, {"./deps/*.md"}), {here / "link.md", here / "note.md"},
                      "a path pattern through a symlink should also match in its target");
    require_discovery(discover_excluding({"."}, {"alias", "link.md", "node_modules"}),
                      {here / "deps" / "a.md", here / "note.md"},
                      "excluding a symlink by name should leave its target to other paths");
}
#endif

BLITZ_MD_TEST(cli_rejects_invalid_exclusions_before_processing) {
    const TempDirectory temp;
    const WorkingDirectory cwd(temp.path);
    put_file(temp.path / "note.md", "pending");
    put_file(temp.path / "docs/a.md", "pending");
    const auto unexpected_format = [](std::string_view) {
        require(false, "usage errors should prevent formatting");
        return std::string{};
    };
    const std::initializer_list<const char*> cases[]{
        {"--check", "note.md", "--exclude"},
        {"--check", "note.md", "--exclude", "--write"},
        {"--check", "--exclude", "node_modules"},
        {"--exclude", "node_modules", "--check"},
        {"--write", "--exclude", "node_modules", "docs"},
        {"--check", "note.md", "--exclude", "--", "x"},
        {"--check", "note.md", "--exclude", "x", "--"},
        {"--check", "note.md", "--exclude", "x", "--", "docs"},
        {"note.md", "--exclude", "x", "--check", "docs"},
        {"--check", "note.md", "--exclude", "x", "--unknown"},
    };

    for (const auto arguments : cases) {
        const auto result = invoke_cli(arguments, unexpected_format);
        require(result.code == 1 && result.output.empty() && result.errors.starts_with("blitz-md: "),
                "invalid exclusions should produce a usage error");
    }
}

BLITZ_MD_TEST(cli_skips_excluded_files_in_both_modes) {
    const TempDirectory temp;
    const WorkingDirectory cwd(temp.path);
    put_file(temp.path / "note.md", "pending");
    put_file(temp.path / "node_modules/a.md", "pending");
    put_file(temp.path / "build-1/b.md", "pending");
    put_file(temp.path / "my folder/c.md", "pending");
    const auto expected = (fs::path(".") / "note.md").string() + "\n";

    const auto check = invoke_cli({"--check", ".", "--exclude", "node_modules", "build-*", "my folder"});
    require(check.code == 2 && check.output == expected && check.errors.empty(),
            "check should skip excluded files");

    const auto excluded_input = invoke_cli({"--check", "node_modules/a.md", "--exclude", "node_modules"});
    require(excluded_input.code == 0 && excluded_input.output.empty() && excluded_input.errors.empty(),
            "exclusions should take priority over input paths");

    const auto missing = invoke_cli({"--check", "node_modules", "--exclude", "missing", "./node_modules"});
    require(missing.code == 0 && missing.output.empty() && missing.errors.empty(),
            "a missing exclusion should produce no output and not change the exit code");

    const auto write = invoke_cli({".", "--exclude", "node_modules", "--exclude", "build-*", "my folder", "--write"});
    require(write.code == 0 && write.output == expected && write.errors.empty(),
            "write should skip excluded files, with options after the exclusions");
    require(read_bytes("note.md") == "formatted\n", "write should rewrite the included file");
    for (const auto* excluded : {"node_modules/a.md", "build-1/b.md", "my folder/c.md"}) {
        require(read_bytes(excluded) == "pending", "write should leave excluded files unchanged");
    }
}
