#include "files.hpp"
#include "test_runner.hpp"

#include <chrono>
#include <fstream>
#include <iterator>
#include <system_error>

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
