#pragma once

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace blitz_md {

struct FileError {
    std::filesystem::path path;
    std::string message;
};

struct FileDiscovery {
    std::vector<std::filesystem::path> paths;
    std::vector<FileError> errors;
};

// If any argument cannot be accessed, returns errors and an empty path list.
// An empty argument list scans the current directory.
//
// Skips files and directories that match an exclusion, without scanning
// excluded directories. An exclusion without a slash is a name or name pattern
// that matches any path component below the current directory, or outside it.
// An exclusion with a slash is a path or path pattern, relative to the current
// directory unless it is absolute, that matches a path or one of its parent
// directories. A path matches if either its spelling or its target does, and a
// path exclusion that leads through a symlink also matches its target. See
// glob.hpp for the pattern syntax.
FileDiscovery discover_markdown_files(std::span<const std::filesystem::path> arguments,
                                      std::span<const std::string> exclusions = {});

// Replaces content with the file's exact bytes. Returns an error message on failure.
std::optional<std::string> read_file(const std::filesystem::path& path, std::string& content);

// Replaces the file's bytes, writing to a symlink's target. Returns an error
// message on failure.
std::optional<std::string> write_file(const std::filesystem::path& path,
                                      std::string_view content);

} // namespace blitz_md
