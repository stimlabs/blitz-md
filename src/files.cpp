#include "files.hpp"

#include <array>
#include <fstream>
#include <limits>
#include <map>
#include <set>
#include <system_error>

namespace blitz_md {

namespace {

namespace fs = std::filesystem;

bool is_markdown(const fs::path& path) {
    return path.filename().native().ends_with(fs::path(".md").native());
}

struct Candidate {
    fs::path path;
    bool directory;
};

using Candidates = std::multimap<fs::path::string_type, Candidate>;

void enqueue(Candidates& pending, const fs::path& path, fs::file_status status) {
    const bool directory = fs::is_directory(status);
    if (directory || (fs::is_regular_file(status) && is_markdown(path))) {
        // Compare directories by the prefix their children will actually have.
        const auto prefix = directory ? path / "" : path;
        pending.emplace(prefix.native(), Candidate{path, directory});
    }
}

std::optional<FileError> read_file(const fs::path& path, std::string& content) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        return FileError{path, "could not open file for reading"};
    }

    std::array<char, 8192> buffer;
    while (stream.read(buffer.data(), buffer.size()) || stream.gcount() != 0) {
        content.append(buffer.data(), static_cast<std::size_t>(stream.gcount()));
    }
    if (stream.bad() || !stream.eof()) {
        return FileError{path, "could not read file"};
    }
    if (content.find('\0') != std::string::npos) {
        return FileError{path, "file contains a NUL byte"};
    }
    return std::nullopt;
}

std::optional<FileError> write_file(const fs::path& path, std::string_view content) {
    if (content.size() > static_cast<std::size_t>(std::numeric_limits<std::streamsize>::max())) {
        return FileError{path, "file is too large to write"};
    }
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    if (!stream) {
        return FileError{path, "could not open file for writing"};
    }
    stream.write(content.data(), static_cast<std::streamsize>(content.size()));
    stream.close();
    if (!stream) {
        return FileError{path, "could not write file"};
    }
    return std::nullopt;
}

} // namespace

FileDiscovery discover_markdown_files(std::span<const fs::path> arguments) {
    const fs::path current_directory{"."};
    if (arguments.empty()) {
        arguments = std::span{&current_directory, 1};
    }

    FileDiscovery result;
    Candidates pending;
    for (const auto& path : arguments) {
        std::error_code error;
        const auto status = fs::status(path, error);
        if (error || !fs::exists(status)) {
            result.errors.push_back({path, error ? error.message() : "path does not exist"});
        } else {
            enqueue(pending, path, status);
        }
    }
    if (!result.errors.empty()) {
        return result;
    }

    std::set<fs::path> visited;
    while (!pending.empty()) {
        const auto candidate = pending.extract(pending.begin());
        const auto& [path, directory] = candidate.mapped();
        std::error_code error;
        const auto canonical = fs::canonical(path, error);
        if (error) {
            result.errors.push_back({path, error.message()});
            continue;
        }
        if (!visited.insert(canonical).second) {
            continue;
        }
        if (!directory) {
            result.paths.push_back(path);
            continue;
        }

        for (fs::directory_iterator entry(path, error), end; entry != end; entry.increment(error)) {
            // Keep the scan prefix's spelling when constructing child paths.
            const auto child = path / entry->path().filename();
            std::error_code status_error;
            const auto status = entry->status(status_error);
            if (status_error) {
                result.errors.push_back({child, status_error.message()});
            } else {
                enqueue(pending, child, status);
            }
        }
        if (error) {
            result.errors.push_back({path, error.message()});
        }
    }
    return result;
}

FileProcessing process_files(std::span<const fs::path> paths, const FileProcessor& process) {
    FileProcessing result;
    for (const auto& path : paths) {
        std::string original;
        if (auto error = read_file(path, original)) {
            result.errors.push_back(*error);
            continue;
        }
        const auto replacement = process(path, original);
        if (replacement && *replacement != original) {
            if (auto error = write_file(path, *replacement)) {
                result.errors.push_back(*error);
            } else {
                result.written.push_back(path);
            }
        }
    }
    return result;
}

} // namespace blitz_md
