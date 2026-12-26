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
FileDiscovery discover_markdown_files(std::span<const std::filesystem::path> arguments);

// Replaces content with the file's exact bytes. Returns an error message on failure.
std::optional<std::string> read_file(const std::filesystem::path& path, std::string& content);

// Replaces the file's bytes, writing to a symlink's target. Returns an error
// message on failure.
std::optional<std::string> write_file(const std::filesystem::path& path,
                                      std::string_view content);

} // namespace blitz_md
