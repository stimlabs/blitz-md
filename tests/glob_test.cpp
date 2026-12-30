#include "glob.hpp"
#include "test_runner.hpp"

#include <chrono>
#include <string>
#include <string_view>
#include <utility>

namespace {

using blitz_md::glob_matches;
using blitz_md::test::add_failure_context;
using blitz_md::test::require;

using Case = std::pair<std::string_view, std::string_view>;

template <std::size_t size>
void require_matches(const Case (&cases)[size], bool expected) {
    for (const auto& [pattern, text] : cases) {
        if (glob_matches(pattern, text) != expected) {
            add_failure_context("pattern \"" + std::string(pattern) + "\", text \"" + std::string(text) + "\"");
            require(false, expected ? "the pattern should match" : "the pattern should not match");
        }
    }
}

} // namespace

BLITZ_MD_TEST(glob_matches_literal_patterns_exactly) {
    const Case matches[]{
        {"node_modules", "node_modules"},
        {"my folder", "my folder"},
        {"docs/generated", "docs/generated"},
        {"/", "/"},
    };
    const Case misses[]{
        {"node_modules", "node_module"},
        {"node_modules", "node_modules2"},
        {"node_modules", "xnode_modules"},
        {"node_modules", "Node_modules"},
        {"docs/generated", "docs/generated/a.md"},
        {"docs/generated", "docs"},
    };
    require_matches(matches, true);
    require_matches(misses, false);
}

BLITZ_MD_TEST(glob_treats_other_glob_syntax_as_literal) {
    const Case matches[]{
        {"a?", "a?"},
        {"[ab]", "[ab]"},
        {"{a,b}", "{a,b}"},
        {"a\\*", "a\\x"},
        {"!a", "!a"},
    };
    const Case misses[]{
        {"a?", "ab"},
        {"[ab]", "a"},
        {"{a,b}", "a"},
        {"a\\*", "a*x"},
        {"!a", "b"},
    };
    require_matches(matches, true);
    require_matches(misses, false);
}

BLITZ_MD_TEST(glob_handles_empty_patterns_and_texts) {
    const Case matches[]{{"", ""}, {"*", ""}, {"**", ""}, {"***", ""}};
    const Case misses[]{{"", "a"}, {"a", ""}, {"a*", ""}, {"*a", ""}, {"", "/"}};
    require_matches(matches, true);
    require_matches(misses, false);
}

BLITZ_MD_TEST(glob_star_matches_within_one_component) {
    const Case matches[]{
        {"build-*", "build-"},
        {"build-*", "build-1"},
        {"*.md", "a.md"},
        {"*.md", ".md"},
        {"a*b", "ab"},
        {"a*b", "axxb"},
        {"a*b", "abab"},
        {"*", "anything"},
        {"docs/*/generated", "docs/api/generated"},
        {"*a*b*", "xxaxxbxx"},
        {"a**b", "a/x/b"},
    };
    const Case misses[]{
        {"build-*", "build"},
        {"build-*", "build-1/x"},
        {"*.md", "a.mdx"},
        {"*.md", "docs/a.md"},
        {"a*b", "axxbc"},
        {"a*b", "a/b"},
        {"*", "a/b"},
        {"*", "/"},
        {"docs/*/generated", "docs/generated"},
        {"docs/*/generated", "docs/api/v1/generated"},
        {"*a*b*", "xxbxxaxx"},
    };
    require_matches(matches, true);
    require_matches(misses, false);
}

BLITZ_MD_TEST(glob_double_star_crosses_components) {
    const Case matches[]{
        {"**", "a/b/c"},
        {"**", "/"},
        {"docs/**", "docs/a/b.md"},
        {"docs/**", "docs/"},
        {"**.md", "a/b.md"},
        {"a/**b", "a/x/yb"},
        {"docs/**/generated", "docs/generated"},
        {"docs/**/generated", "docs/api/generated"},
        {"docs/**/generated", "docs/api/v1/generated"},
        {"**/generated", "generated"},
        {"**/generated", "a/b/generated"},
        {"/**/generated", "/generated"},
        {"***", "a/b"},
        {"docs/***/generated", "docs/generated"},
        {"**/**/a", "a"},
        {"**/**/a", "x/y/a"},
    };
    const Case misses[]{
        {"docs/**", "docs"},
        {"docs/**", "doc/a"},
        {"docs/**/generated", "docs/generatedx"},
        {"docs/**/generated", "docs/api/xgenerated"},
        {"docs/**/generated", "docsgenerated"},
        {"docs/**/generated", "docs//generated/a"},
        {"**/generated", "agenerated"},
        {"**/generated", "/agenerated"},
        {"a/**b", "a/x/yc"},
    };
    require_matches(matches, true);
    require_matches(misses, false);
}

BLITZ_MD_TEST(glob_matches_many_wildcards_in_polynomial_time) {
    std::string pattern;
    for (int index = 0; index < 100; ++index) {
        pattern += "*a";
    }
    pattern += "*b";
    const std::string text(10000, 'a');
    std::string double_star_pattern;
    for (int index = 0; index < 100; ++index) {
        double_star_pattern += "**/a";
    }
    double_star_pattern += "/b";
    std::string path;
    for (int index = 0; index < 2000; ++index) {
        path += "a/";
    }

    const auto start = std::chrono::steady_clock::now();
    require(!glob_matches(pattern, text), "the pattern should not match without a final b");
    require(glob_matches(pattern, text + "b"), "the pattern should match with a final b");
    require(!glob_matches(double_star_pattern, path + "c"), "the path pattern should not match");
    // A backtracking matcher would take longer than the age of the universe here.
    require(std::chrono::steady_clock::now() - start < std::chrono::seconds(5),
            "matching many wildcards should not take exponential time");
}
