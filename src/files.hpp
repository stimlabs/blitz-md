#pragma once

#include <filesystem>
#include <functional>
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

struct FileProcessing {
    std::vector<std::filesystem::path> written;
    std::vector<FileError> errors;
};

// The callback receives each readable document in order. Return replacement bytes
// to request a write, or std::nullopt to leave the file unchanged.
using FileProcessor = std::function<std::optional<std::string>(
    const std::filesystem::path&, std::string_view)>;

FileProcessing process_files(std::span<const std::filesystem::path> paths,
                             const FileProcessor& process);

} // namespace blitz_md
