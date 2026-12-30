#include "glob.hpp"

#include <cstddef>
#include <vector>

namespace blitz_md {

namespace {

// Each function advances the set of text prefixes that the pattern read so
// far can match, so matching never backtracks.
using Reachable = std::vector<bool>;

void match_literal(Reachable& reachable, std::string_view text, char literal) {
    for (std::size_t end = text.size(); end > 0; --end) {
        reachable[end] = reachable[end - 1] && text[end - 1] == literal;
    }
    reachable[0] = false;
}

// Matches any characters, or any characters except `/`.
void match_star(Reachable& reachable, std::string_view text, bool crosses_slashes) {
    for (std::size_t end = 1; end <= text.size(); ++end) {
        const bool extends = crosses_slashes || text[end - 1] != '/';
        reachable[end] = reachable[end] || (reachable[end - 1] && extends);
    }
}

// Matches `**/`: nothing, or any characters that end with `/`.
void match_directories(Reachable& reachable, std::string_view text) {
    bool reached_before = false;
    for (std::size_t end = 0; end <= text.size(); ++end) {
        const bool can_extend = reached_before && text[end - 1] == '/';
        reached_before = reached_before || reachable[end];
        reachable[end] = reachable[end] || can_extend;
    }
}

} // namespace

bool glob_matches(std::string_view pattern, std::string_view text) {
    Reachable reachable(text.size() + 1, false);
    reachable[0] = true;
    std::size_t position = 0;
    while (position < pattern.size()) {
        if (pattern[position] != '*') {
            match_literal(reachable, text, pattern[position]);
            ++position;
            continue;
        }

        const auto run_start = position;
        while (position < pattern.size() && pattern[position] == '*') {
            ++position;
        }
        const bool crosses_slashes = position - run_start >= 2;
        const bool starts_component = run_start == 0 || pattern[run_start - 1] == '/';
        const bool ends_component = position < pattern.size() && pattern[position] == '/';
        if (crosses_slashes && starts_component && ends_component) {
            match_directories(reachable, text);
            ++position;
        } else {
            match_star(reachable, text, crosses_slashes);
        }
    }
    return reachable[text.size()];
}

} // namespace blitz_md
