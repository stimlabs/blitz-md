#include "files.hpp"
#include "glob.hpp"

#include <algorithm>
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

// Path components have no trailing separator, so exclusions don't either.
fs::path without_trailing_separator(fs::path path) {
    while (!path.has_filename() && path.has_relative_path()) {
        path = path.parent_path();
    }
    return path;
}

std::size_t common_component_count(const fs::path& path, const fs::path& other) {
    std::size_t count = 0;
    for (auto part = path.begin(), other_part = other.begin();
         part != path.end() && other_part != other.end() && *part == *other_part;
         ++part, ++other_part) {
        ++count;
    }
    return count;
}

class Exclusions {
public:
    Exclusions(std::span<const std::string> values, const fs::path& current_directory)
        : current_directories_{current_directory} {
        std::error_code error;
        const auto target = fs::canonical(current_directory, error);
        if (!error && target != current_directory) {
            current_directories_.push_back(target);
        }
        for (const auto& value : values) {
            if (value.find('/') == std::string::npos) {
                names_.push_back(value);
            } else {
                add_path(value);
            }
        }
    }

    // Matches a path as spelled, relative to the current directory unless absolute.
    bool matches_spelling(const fs::path& path) const {
        return !empty() && matches(absolute(path));
    }

    // Matches the canonical path that a path leads to.
    bool matches_target(const fs::path& canonical) const {
        return !empty() && matches(canonical);
    }

private:
    bool empty() const { return names_.empty() && paths_.empty(); }

    fs::path absolute(const fs::path& path) const {
        return without_trailing_separator((current_directories_.front() / path).lexically_normal());
    }

    void add_path(const std::string& value) {
        const auto pattern = absolute(value).generic_string();
        paths_.push_back(pattern);

        // Resolve the directories before the first wildcard, so that a path
        // through a symlink also matches its target. A missing path matches nothing.
        const auto wildcard = pattern.find('*');
        const auto split = wildcard == std::string::npos ? pattern.size() : pattern.rfind('/', wildcard);
        if (split == std::string::npos || split == 0) {
            return;
        }
        std::error_code error;
        const auto target = fs::canonical(pattern.substr(0, split), error);
        if (error) {
            return;
        }
        auto resolved = target.generic_string() + pattern.substr(split);
        if (resolved != pattern) {
            paths_.push_back(std::move(resolved));
        }
    }

    // Expects an absolute, lexically normal path.
    bool matches(const fs::path& path) const {
        fs::path prefix;
        for (const auto& part : path) {
            prefix /= part;
            const auto spelling = prefix.generic_string();
            if (std::ranges::any_of(paths_, [&](const auto& pattern) { return glob_matches(pattern, spelling); })) {
                return true;
            }
        }
        return matches_name(path);
    }

    // Names never match the current directory or its parents.
    bool matches_name(const fs::path& path) const {
        std::size_t skipped = 0;
        for (const auto& directory : current_directories_) {
            skipped = std::max(skipped, common_component_count(path, directory));
        }
        std::size_t index = 0;
        for (const auto& part : path) {
            if (index++ < skipped) {
                continue;
            }
            const auto name = part.generic_string();
            if (std::ranges::any_of(names_, [&](const auto& pattern) { return glob_matches(pattern, name); })) {
                return true;
            }
        }
        return false;
    }

    std::vector<fs::path> current_directories_;
    std::vector<std::string> names_;
    std::vector<std::string> paths_;
};

} // namespace

FileDiscovery discover_markdown_files(std::span<const fs::path> arguments,
                                      std::span<const std::string> exclusions) {
    const fs::path current_directory{"."};
    if (arguments.empty()) {
        arguments = std::span{&current_directory, 1};
    }

    FileDiscovery result;
    std::error_code directory_error;
    const auto current = exclusions.empty() ? fs::path{} : fs::current_path(directory_error);
    if (directory_error) {
        result.errors.push_back({current_directory, directory_error.message()});
        return result;
    }
    const Exclusions excluded(exclusions, current);

    Candidates pending;
    for (const auto& path : arguments) {
        std::error_code error;
        const auto status = fs::status(path, error);
        if (error || !fs::exists(status)) {
            result.errors.push_back({path, error ? error.message() : "path does not exist"});
        } else if (!excluded.matches_spelling(path)) {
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
        // An excluded alias doesn't count as a visit, so another alias can still be processed.
        if (excluded.matches_target(canonical)) {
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
            if (excluded.matches_spelling(child)) {
                continue;
            }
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

std::optional<std::string> read_file(const fs::path& path, std::string& content) {
    content.clear();
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        return "could not open file for reading";
    }

    std::array<char, 8192> buffer;
    while (stream.read(buffer.data(), buffer.size()) || stream.gcount() != 0) {
        content.append(buffer.data(), static_cast<std::size_t>(stream.gcount()));
    }
    if (stream.bad() || !stream.eof()) {
        return "could not read file";
    }
    return std::nullopt;
}

std::optional<std::string> write_file(const fs::path& path, std::string_view content) {
    if (content.size() > static_cast<std::size_t>(std::numeric_limits<std::streamsize>::max())) {
        return "file is too large to write";
    }
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    if (!stream) {
        return "could not open file for writing";
    }
    stream.write(content.data(), static_cast<std::streamsize>(content.size()));
    stream.close();
    if (!stream) {
        return "could not write file";
    }
    return std::nullopt;
}

} // namespace blitz_md
