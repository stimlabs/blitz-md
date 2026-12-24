#include "commonmark_corpus.hpp"
#include "document_equivalence.hpp"
#include "formatting/inline.hpp"
#include "matching/inline.hpp"
#include "test_runner.hpp"

#include <cstddef>
#include <memory_resource>
#include <string>
#include <utility>

namespace {

using namespace blitz_md;
using blitz_md::test::corpus;
using blitz_md::test::require;

std::string format(std::span<const Inline> nodes) {
    BufferOutput output;
    format_inline(nodes, output);
    return output.bytes();
}

void check_inline(std::string_view source, std::string_view expected, std::string_view kinds,
                  std::string_view expected_text_before_hard_break = {}) {
    Document input{std::string(source)};
    const auto children = match_inline(input.input, input.arena);
    const Block before = Paragraph{children};
    input.blocks = std::span(&before, 1);

    constexpr char node_kinds[] = {'T', 'E', 'S', 'C', 's', 'h', 'L', 'I', 'V'};
    static_assert(sizeof(node_kinds) == std::variant_size_v<Inline>);
    std::string matched;
    for (const auto& node : children) {
        matched += node_kinds[node.index()];
    }
    require(matched == kinds, "unexpected inline structure: " + matched);

    Document output{format(children)};
    require(output.input == expected, "unexpected formatted bytes: " + output.input);

    const auto rematched = match_inline(output.input, output.arena);
    if (!expected_text_before_hard_break.empty()) {
        require(rematched.size() >= 2 && std::holds_alternative<HardBreak>(rematched[1]),
                "expected a hard break after the first text node");
        const auto* text = std::get_if<Text>(&rematched.front());
        require(text && text->source == expected_text_before_hard_break,
                "unexpected text before the hard break");
    }
    const Block after = Paragraph{rematched};
    output.blocks = std::span(&after, 1);
    const auto mismatch = document_difference(input, output);
    require(!mismatch, mismatch.value_or(""));
    require(format(rematched) == output.input, "formatting again changed the output");
}

// Counts wrappers of kind Node directly nested from the single top-level node.
template <typename Node>
std::size_t nesting_depth(std::span<const Inline> nodes) {
    std::size_t depth = 0;
    while (nodes.size() == 1) {
        const auto* node = std::get_if<Node>(&nodes.front());
        if (!node) {
            break;
        }
        ++depth;
        nodes = node->children;
    }
    return depth;
}

template <typename Node>
void require_source_nesting(std::string_view source, std::size_t depth) {
    std::pmr::monotonic_buffer_resource arena;
    require(nesting_depth<Node>(match_inline(source, arena)) == depth,
            "unexpected source nesting depth for: " + std::string(source));
}

std::string_view example(int number) {
    std::string_view source = corpus.get_example(number).markdown;
    if (source.ends_with('\n')) {
        source.remove_suffix(1);
    }
    return source;
}

} // namespace

BLITZ_MD_TEST(inline_escapes_and_entities_preserve_source) {
    for (const int number : {12, 13, 26, 27, 29, 30, 39}) {
        const auto source = example(number);
        check_inline(source, source, "T");
    }
    check_inline(example(25),
        "&nbsp; &amp; &copy; &AElig; &Dcaron; &frac34; &HilbertSpace; &DifferentialD; "
        "&ClockwiseContourIntegral; &ngE;", "TsTsT");
    constexpr std::string_view escaped = R"(\<em> \&amp; \`text`)";
    check_inline(escaped, escaped, "T");
}

BLITZ_MD_TEST(inline_code_spans_preserve_fences_and_contents) {
    for (const int number : {17, 35, 328, 329, 330, 331, 332, 333, 335, 336, 337, 339, 340, 640, 641}) {
        const auto source = example(number);
        check_inline(source, source, "C");
    }
    for (const int number : {347, 348}) {
        const auto source = example(number);
        check_inline(source, source, "T");
    }
    for (const int number : {338, 343}) {
        const auto source = example(number);
        check_inline(source, source, "CT");
    }
    const auto tag_then_tick = example(344);
    check_inline(tag_then_tick, tag_then_tick, "VT");
    const auto unmatched_then_matched = example(349);
    check_inline(unmatched_then_matched, unmatched_then_matched, "TC");
    check_inline("a `\r\n \tx  \r y`\n \t b", "a `\r\n \tx  \r y` b", "TCsT");
    check_inline(R"(\``code`)", R"(\``code`)", "TC");
}

BLITZ_MD_TEST(inline_autolinks_and_html_are_verbatim) {
    for (const int number : {20, 21, 594, 597, 598, 603, 604, 605, 616, 642, 643}) {
        const auto source = example(number);
        check_inline(source, source, "V");
    }
    for (const int number : {625, 627, 628, 629, 630, 631}) {
        const auto source = example(number);
        check_inline(source, source, "TV");
    }
    for (const int number : {602, 606, 608, 609, 619, 620, 622, 624, 632}) {
        const auto source = example(number);
        check_inline(source, source, "T");
    }
    const auto autolink_then_tick = example(346);
    check_inline(autolink_then_tick, autolink_then_tick, "VT");
    const auto multiline_tags = example(615);
    check_inline(multiline_tags, multiline_tags, "VV");
    check_inline("x <a href=\"foo  \r\n\tbar\">\r   y",
                 "x <a href=\"foo  \r\n\tbar\"> y", "TVsT");
    check_inline("x <!--> <!---> y", "x <!--> <!---> y", "TVTVT");
}

BLITZ_MD_TEST(inline_delimited_html_handles_repeated_openers) {
    constexpr std::string_view closed = "<!-- a --><!-- b --><? a ?><? b ?>"
                                        "<![CDATA[a]]><![CDATA[b]]><!A a><!B b>";
    check_inline(closed, closed, "VVVVVVVV");

    constexpr std::string_view mixed = "x <!-- a <!-- b --> <!-- c <!-- d";
    check_inline(mixed, mixed, "TVT");

    std::string unclosed;
    for (int i = 0; i < 1024; ++i) {
        unclosed += "<!-- <? <![CDATA[ <!A ";
    }
    unclosed += "end";
    check_inline(unclosed, unclosed, "T");
}

BLITZ_MD_TEST(inline_breaks_format_with_contextual_whitespace) {
    check_inline(example(16), "foo\\\nbar", "ThT");
    for (const int number : {633, 634, 635}) {
        check_inline(example(number), "foo\\\nbaz", "ThT");
    }
    for (const int number : {636, 637}) {
        check_inline(example(number), "foo\\\n     bar", "ThT");
    }
    for (const int number : {648, 649}) {
        check_inline(example(number), "foo baz", "TsT");
    }
    check_inline("a\t \r\n \tb\t\r c  \r\n\t d \t", "a b c\\\n\t d", "TsTsThT");
    check_inline("a\\\\\r\nb", "a\\\\ b", "TsT");
    check_inline(R"(a\  )" "\nb", R"(a\\\)" "\nb", "ThT", R"(a\\)");
    check_inline(R"(a\\  )" "\r\nb", R"(a\\\)" "\nb", "ThT", R"(a\\)");
    check_inline(R"(a\ )" "\n" R"(\)" "\nb", R"(a\ \)" "\nb", "TshT", R"(a\ )");
    check_inline(R"(a\ \)" "\nb", R"(a\ \)" "\nb", "ThT", R"(a\ )");
    check_inline(example(644), "foo\\", "T");
    check_inline(example(645), "foo", "T");
    check_inline(" \t", "", "");
    check_inline("", "", "");
}

BLITZ_MD_TEST(inline_emphasis_uses_commonmark_delimiter_runs) {
    for (const int number : {351, 352, 353, 358, 359, 360, 361, 362, 363, 365, 366,
                             368, 374, 375, 379, 380, 383, 385, 386, 387, 388, 400,
                             401, 420, 421, 434, 435, 436, 439, 448, 451}) {
        const auto source = example(number);
        check_inline(source, source, "T");
    }
    check_inline("*€*charlie.", "*€*charlie.", "T");
    check_inline("«_слово_»", "«*слово*»", "TET");
    check_inline(example(357), "*foo bar*", "E");
    check_inline(example(382), "**foo bar**", "S");
    check_inline(example(405), "*foo bar*", "E");
    check_inline(example(406), "*foo **bar** baz*", "E");
    check_inline(example(411), "*foo**bar**baz*", "E");
    check_inline(example(412), "*foo**bar*", "E");
    {
        std::pmr::monotonic_buffer_resource arena;
        const auto nodes = match_inline(example(418), arena);
        const auto* outer = nodes.size() == 1 ? std::get_if<Emphasis>(&nodes.front()) : nullptr;
        require(outer && outer->children.size() == 3, "expected emphasis around three children");
        const auto* strong = std::get_if<StrongEmphasis>(&outer->children[1]);
        require(strong && strong->children.size() == 3, "expected strong emphasis inside emphasis");
        const auto* inner = std::get_if<Emphasis>(&strong->children[1]);
        require(inner && inner->children.size() == 1, "expected emphasis inside strong emphasis");
        const auto* baz = std::get_if<Text>(&inner->children.front());
        require(baz && baz->source == "baz", "expected emphasis around baz");
    }
    check_inline(example(418), "*foo **bar *baz* bim** bop*", "E");
    check_inline(example(424), "**foo *bar* baz**", "S");
    check_inline(example(430), "***foo* bar**", "S");
    check_inline(example(469), "*foo _bar* baz_", "ET");
    check_inline(example(478), "*a `*`*", "E");
    check_inline(example(479), "*a `_`*", "E");
    check_inline("_a <i title=\"*\">b</i>_", "*a <i title=\"*\">b</i>*", "E");
}

BLITZ_MD_TEST(inline_emphasis_merges_directly_nested_nodes_of_the_same_kind) {
    check_inline(example(369), "*(foo)*", "E");
    check_inline(example(389), "**foo, bar, baz**", "S");
    check_inline(example(407), "*foo bar baz*", "E");
    check_inline(example(408), "*foo bar*", "E");
    check_inline(example(409), "*foo bar*", "E");
    for (const int number : {461, 463}) {
        require_source_nesting<Emphasis>(example(number), 2);
        check_inline(example(number), "*foo*", "E");
    }
    for (const auto& [number, depth] : {std::pair<int, std::size_t>{464, 2}, {465, 2}, {466, 3}}) {
        require_source_nesting<StrongEmphasis>(example(number), depth);
        check_inline(example(number), "**foo**", "S");
    }
    check_inline(example(468), "***foo***", "E");
    check_inline(example(417), "foo**bar*****baz", "TST");
}

BLITZ_MD_TEST(inline_emphasis_escapes_only_conflicting_literal_asterisks) {
    check_inline(example(437), example(437), "TE");
    check_inline(example(440), example(440), "TS");
    check_inline(example(442), "**foo*", "TE");
    check_inline(example(443), "*foo**", "ET");
    check_inline(example(450), R"(foo *\**)", "TE");
    check_inline(example(453), R"(foo **\***)", "TS");
    check_inline(example(470), R"(*foo **bar \*baz bim** bam*)", "E");
    check_inline("_a * b_ and *", "*a * b* and *", "ET");
    check_inline("_a*_*", R"(*a\***)", "ET");
    check_inline(R"(_a\*_)", R"(*a\**)", "E");
}


BLITZ_MD_TEST(inline_emphasis_canonicalizes_colliding_delimiters) {
    check_inline("*foo*_bar_ and _baz_", "*foobar* and *baz*", "EETE");
    check_inline("**_foo_ bar**", "***foo* bar**", "S");
    check_inline("**_foo_**", "***foo***", "S");
    check_inline("**a**__b__", "**ab**", "SS");
    check_inline("*a*_*b*_", "*ab*", "EE");
    check_inline("*a*_b*_", R"(*ab\**)", "EE");
}


BLITZ_MD_TEST(inline_emphasis_merges_mixed_wrappers_over_the_same_content) {
    check_inline("*__*a*__*", "***a***", "E");
    check_inline("**_**a**_**", "***a***", "S");
    check_inline("_**a**_*__b__*", "***ab***", "EE");
    check_inline("__*a*__**_b_**", "***ab***", "SS");
    check_inline("***a***__*b*__", "***ab***", "ES");
    check_inline("__*a*__***b***", "***ab***", "SE");
}

BLITZ_MD_TEST(inline_emphasis_merges_the_style_shared_at_a_boundary) {
    check_inline("__*a*__*b*", "***a**b*", "SE");
    check_inline("*a*__*b*__", "*a**b***", "ES");
    check_inline("_**a**_**b**", "***a*b**", "ES");
    check_inline("**a**_**b**_", "**a*b***", "SE");
}
