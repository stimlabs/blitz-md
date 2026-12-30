#pragma once

#include <string_view>

namespace blitz_md {

// Returns whether the pattern matches the whole text, without accessing the
// filesystem. `*` matches any characters except `/`, and `**` matches any
// characters including `/`. A `**` that fills a whole path component, as in
// `a/**/b` or `**/b`, can also match no component at all, so `a/**/b` matches
// `a/b`. A run of more than two `*` behaves like `**`. Every other character,
// including `?`, `[`, and `{`, matches only itself.
//
// Matching takes time proportional to the pattern length times the text length.
bool glob_matches(std::string_view pattern, std::string_view text);

} // namespace blitz_md
