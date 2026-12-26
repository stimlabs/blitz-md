#include "commonmark_corpus.hpp"
#include "document_equivalence.hpp"
#include "formatting/inline.hpp"
#include "matching/inline.hpp"
#include "test_runner.hpp"

#include <algorithm>
#include <cstddef>
#include <memory_resource>
#include <string>
#include <utility>

namespace {

using namespace blitz_md;
using blitz_md::test::corpus;
using blitz_md::test::require;

// One letter per Inline alternative, in variant order.
constexpr char node_kinds[] = {'T', 'E', 'S', 'C', 's', 'h', 'L', 'I', 'V'};
static_assert(sizeof(node_kinds) == std::variant_size_v<Inline>);

std::string format(std::span<const Inline> nodes, const LinkReferenceLabels& references = {}) {
    BufferOutput output;
    format_inline(nodes, output, references);
    return output.bytes();
}

void check_inline_with(std::string_view source, std::string_view expected, std::string_view kinds,
                       const LinkReferenceLabels& references,
                       std::string_view expected_text_before_hard_break) {
    Document input{std::string(source)};
    const auto children = match_inline(input.input, input.arena, references);
    const Block before = Paragraph{children};
    input.blocks = std::span(&before, 1);

    std::string matched;
    for (const auto& node : children) {
        matched += node_kinds[node.index()];
    }
    require(matched == kinds, "unexpected inline structure: " + matched);

    Document output{format(children, references)};
    require(output.input == expected, "unexpected formatted bytes: " + output.input);

    const auto rematched = match_inline(output.input, output.arena, references);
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
    require(format(rematched, references) == output.input, "formatting again changed the output");
}

void check_inline(std::string_view source, std::string_view expected, std::string_view kinds,
                  std::string_view expected_text_before_hard_break = {}) {
    check_inline_with(source, expected, kinds, {}, expected_text_before_hard_break);
}

void check_links(std::string_view source, std::string_view expected, std::string_view kinds,
                 const LinkReferenceLabels& references = {}) {
    check_inline_with(source, expected, kinds, references, {});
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

// Describes the inline tree, nesting the children of emphasis and the labels
// of links and images in brackets, such as "TE[TS[T]]".
std::string inline_structure(std::span<const Inline> nodes) {
    std::string result;
    for (const auto& node : nodes) {
        result += node_kinds[node.index()];
        std::span<const Inline> children;
        if (const auto* emphasis = std::get_if<Emphasis>(&node)) {
            children = emphasis->children;
        } else if (const auto* strong = std::get_if<StrongEmphasis>(&node)) {
            children = strong->children;
        } else if (const auto* link = std::get_if<Link>(&node)) {
            children = link->label;
        } else if (const auto* image = std::get_if<Image>(&node)) {
            children = image->label;
        } else {
            continue;
        }
        result += '[' + inline_structure(children) + ']';
    }
    return result;
}

void require_structure(std::string_view source, std::string_view expected) {
    std::pmr::monotonic_buffer_resource arena;
    const auto structure = inline_structure(match_inline(source, arena));
    require(structure == expected, "unexpected nesting " + structure + " for: " + std::string(source));
}

std::string_view example(int number) {
    std::string_view source = corpus.get_example(number).markdown;
    if (source.ends_with('\n')) {
        source.remove_suffix(1);
    }
    return source;
}

// Returns the only block of a corpus example that is not a link reference definition.
std::string_view example_paragraph(int number) {
    std::string_view rest = example(number);
    std::string_view paragraph;
    while (!rest.empty()) {
        const auto end = rest.find("\n\n");
        const auto block = rest.substr(0, end);
        if (block.find("]: ") == std::string_view::npos) {
            require(paragraph.empty(), "expected one paragraph in example " + std::to_string(number));
            paragraph = block;
        }
        rest = end == std::string_view::npos ? std::string_view{} : rest.substr(end + 2);
    }
    return paragraph;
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
    check_inline("a `\r\n \tx  \r y`\n \t b", "a `\n \tx  \n y` b", "TCsT");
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
                 "x <a href=\"foo  \n\tbar\"> y", "TVsT");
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
    check_inline("a  \n   b\\\n \t c", "a\\\nb\\\n \t c", "ThThT");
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

BLITZ_MD_TEST(inline_links_and_images_keep_targets_as_written) {
    for (const int number : {482, 483, 484, 485, 486, 487, 489, 492, 495, 496, 498,
                             499, 500, 502, 503, 504, 505, 506, 507, 509, 572, 578,
                             580, 581}) {
        const auto source = example(number);
        const bool image = source.starts_with('!');
        const auto lines = std::count(source.begin(), source.end(), '\n') + 1;
        std::string kinds;
        for (std::ptrdiff_t line = 0; line < lines; ++line) {
            kinds += line == 0 ? "" : "s";
            kinds += image ? 'I' : 'L';
        }
        std::string expected(source);
        std::replace(expected.begin(), expected.end(), '\n', ' ');
        check_links(source, expected, kinds);
    }
    for (const int number : {488, 490, 493, 497, 508, 511}) {
        const auto source = example(number);
        std::string expected(source);
        std::replace(expected.begin(), expected.end(), '\n', ' ');
        check_links(source, expected, number == 490 ? "TsT" : "T");
    }
    check_links(example(491), example(491), "TVT");
    check_links(example(494), "[a](<b)c [a](<b)c> [a](<b>c)", "TsTsTVT");
    check_links(example(579), example(579), "TI");
    for (std::string_view rest = example(501); !rest.empty();) {
        const auto end = rest.find("\n\n");
        const auto paragraph = rest.substr(0, end);
        check_links(paragraph, paragraph, "L");
        rest = end == std::string_view::npos ? std::string_view{} : rest.substr(end + 2);
    }
    check_links(R"([a](*b*_c_ "**d**") *e*)", R"([a](*b*_c_ "**d**") *e*)", "LTE");
    check_links("_[a](<b c>)_ [d](e)", "*[a](<b c>)* [d](e)", "ETL");
    check_links("[a](b)  \nc", "[a](b)\\\nc", "LhT");
    check_links("[a](b)\n  c", "[a](b) c", "LsT");

    std::pmr::monotonic_buffer_resource arena;
    const auto nodes = match_inline(R"(![a *b*](c "d"))", arena);
    const auto* image = nodes.size() == 1 ? std::get_if<Image>(&nodes.front()) : nullptr;
    require(image && image->label.size() == 2 && std::holds_alternative<Emphasis>(image->label[1]),
            "expected an image label with emphasis");
    require(image->target.size() == 1 && image->target.front() == R"((c "d"))",
            "expected the image target as written");
    require(image->reference_label.empty(), "expected no reference label for an inline image");
}

BLITZ_MD_TEST(inline_reference_links_resolve_against_passed_definitions) {
    const auto check_reference = [](int number, std::string_view kinds,
                                    const LinkReferenceLabels& references,
                                    std::string_view expected = {}) {
        const auto source = example_paragraph(number);
        check_links(source, expected.empty() ? source : expected, kinds, references);
    };
    check_reference(527, "L", {"bar"});
    for (const int number : {528, 529, 530, 531}) {
        check_reference(number, "L", {"ref"});
    }
    check_reference(532, "TLTL", {"ref"});
    check_reference(533, "TETL", {"ref"});
    check_reference(534, "TL", {"ref"});
    check_reference(535, "LT", {"ref"});
    check_reference(536, "TV", {"ref"});
    check_reference(537, "TC", {"ref"});
    check_reference(538, "TV", {"ref"});
    check_reference(539, "L", {"bar"});
    check_reference(540, "L", {"SS"});
    check_reference(541, "L", {"Foo\n  bar"});
    check_reference(542, "TL", {"bar"});
    check_reference(543, "TsL", {"bar"}, "[foo] [bar]");
    check_reference(544, "L", {"foo"});
    check_reference(545, "T", {"foo!"});
    check_reference(546, "T", {"ref["});
    check_reference(547, "T", {"ref[bar]"});
    check_reference(548, "T", {"[[foo]]"});
    check_reference(549, "L", {R"(ref\[)"});
    check_reference(550, "L", {R"(bar\\)"});
    check_reference(551, "T", {""});
    check_reference(552, "TsT", {"\n "}, "[ ]");
    for (const int number : {553, 555, 557, 561}) {
        check_reference(number, "L", {"foo"});
    }
    check_reference(554, "L", {"*foo* bar"});
    check_reference(556, "LsT", {"foo"}, "[foo] []");
    check_reference(558, "L", {"*foo* bar"});
    check_reference(559, "TLT", {"*foo* bar"});
    check_reference(560, "TL", {"foo"});
    check_reference(562, "LT", {"foo"});
    check_reference(563, "T", {"foo"});
    check_reference(564, "TL", {"foo*"});
    check_reference(565, "L", {"foo", "bar"});
    check_reference(566, "L", {"foo"});
    check_reference(567, "L", {"foo"});
    check_reference(568, "LT", {"foo"});
    check_reference(569, "TL", {"baz"});
    check_reference(570, "LL", {"baz", "bar"});
    check_reference(571, "TL", {"baz", "foo"});

    check_reference(573, "I", {"foo *bar*"});
    check_reference(576, "I", {"foo *bar*"});
    check_reference(577, "I", {"FOOBAR"});
    check_reference(582, "I", {"bar"});
    check_reference(583, "I", {"BAR"});
    for (const int number : {584, 586, 588, 591}) {
        check_reference(number, "I", {"foo"});
    }
    check_reference(585, "I", {"*foo* bar"});
    check_reference(587, "IsT", {"foo"}, "![foo] []");
    check_reference(589, "I", {"*foo* bar"});
    check_reference(590, "T", {"[foo]"});
    check_reference(592, "T", {"foo"});
    check_reference(593, "TL", {"foo"});

    check_links("[foo][bar]", "[foo][bar]", "T");
    check_links("[foo]", "[foo]", "T", {"bar"});
    check_links("[foo][ ]", "[foo][ ]", "LT", {"foo"});
    check_links("[a\nb] [a\nb][]", "[a b] [a b][]", "LTL", {"a b"});

    std::pmr::monotonic_buffer_resource arena;
    const auto nodes = match_inline("[Foo][] [x][Foo] [Foo]", arena, {"foo"});
    require(nodes.size() == 5, "expected three references");
    const auto& collapsed = std::get<Link>(nodes[0]);
    const auto& full = std::get<Link>(nodes[2]);
    const auto& shortcut = std::get<Link>(nodes[4]);
    require(collapsed.target.size() == 1 && collapsed.target.front() == "[]" &&
            collapsed.reference_label.size() == 1 && collapsed.reference_label.front() == "Foo",
            "unexpected collapsed reference");
    require(full.target.size() == 1 && full.target.front() == "[Foo]" &&
            full.reference_label.empty(), "unexpected full reference");
    require(shortcut.target.empty() && shortcut.reference_label.size() == 1 &&
            shortcut.reference_label.front() == "Foo", "unexpected shortcut reference");
}

BLITZ_MD_TEST(inline_links_respect_label_and_nesting_limits) {
    const std::string longest(999, 'a');
    check_links("[" + longest + "]", "[" + longest + "]", "L", {longest});
    const std::string too_long(1000, 'a');
    check_links("[" + too_long + "]", "[" + too_long + "]", "T", {too_long});
    check_links("[a][" + longest + "]", "[a][" + longest + "]", "L", {longest});
    check_links("[a][" + too_long + "]", "[a][" + too_long + "]", "T", {too_long});

    const auto nested = [](std::size_t depth) {
        return "[a](" + std::string(depth, '(') + "b" + std::string(depth, ')') + ")";
    };
    check_links(nested(32), nested(32), "L");
    check_links(nested(33), nested(33), "T");
}

BLITZ_MD_TEST(inline_links_keep_later_openers_active_inside_open_brackets) {
    check_links("[a [b](c) [d](e)](f)", "[a [b](c) [d](e)](f)", "TLTLT");
    check_links("![a [b](c) [d](e)](f)", "![a [b](c) [d](e)](f)", "I");
}

BLITZ_MD_TEST(inline_links_handle_repeated_unmatched_brackets) {
    std::string source;
    for (int i = 0; i < 20000; ++i) {
        source += "[a ![b ";
    }
    source += "] ] c";
    check_links(source, source, "T");
}

BLITZ_MD_TEST(inline_link_labels_format_emphasis_with_link_precedence) {
    check_links(example(516), example(516), "L");
    check_links("[_a_ __b__ `_c_`](d) ![_e_](f)", "[*a* **b** `_c_`](d) ![*e*](f)", "LTI");
    check_links("[_a_][ref]", "[*a*][ref]", "L", {"ref"});
    check_links(example(512), example(512), "L");
    check_links(example(513), example(513), "T");
    check_links(example(514), example(514), "TL");
    check_links(example(515), example(515), "L");
    for (const int number : {517, 520, 574, 575}) {
        check_links(example(number), example(number), number == 517 ? "L" : "I");
    }
    check_links(example(518), example(518), "TLT");
    check_links(example(519), example(519), "TET");
    check_links(example(521), example(521), "TL");
    check_links(example(522), example(522), "L");
    check_links(example(523), example(523), "ET");
    check_links(example(524), example(524), "TV");
    check_links(example(525), example(525), "TC");
    check_links(example(526), example(526), "TV");
    check_links("_a [b_](c)", "_a [b_](c)", "TL");
    check_links("*a [b*", "*a [b*", "E");
}

BLITZ_MD_TEST(inline_reference_labels_keep_naming_their_definition) {
    // Formatting these labels would change the definition they refer to.
    check_links("[_foo_] [_foo_][]", "[_foo_] [_foo_][]", "LTL", {"_foo_"});
    check_links("![__a__ b\n c]", "![__a__ b\n c]", "I", {"__a__ b c"});
    check_links("[a\\*b]", "[a\\*b]", "L", {"a\\*b"});
    check_links("[*a*\n  b]", "[*a* b]", "L", {"*a* b"});
}

BLITZ_MD_TEST(inline_link_titles_keep_line_endings_and_indentation) {
    const auto source = example(510);
    check_links(source, source, "L");
    check_links("a [b](c \"d  \r\n   e\")\n  f", "a [b](c \"d  \n   e\") f", "TLsT");
    check_links("![b](c 'd\n\te') [f](\n  g (h\n i))", "![b](c 'd\n\te') [f](\n  g (h\n i))", "ITL");
    check_links("[b][c\n  d]  \ne", "[b][c\n  d]\\\ne", "LhT", {"c d"});

    std::pmr::monotonic_buffer_resource arena;
    const auto nodes = match_inline("[b](c \"d\r\n  e\")", arena);
    const auto* link = nodes.size() == 1 ? std::get_if<Link>(&nodes.front()) : nullptr;
    require(link && link->target.size() == 2 && link->target[0] == "(c \"d\r\n" &&
            link->target[1] == "  e\")", "expected the title's line ending in the target");
}

BLITZ_MD_TEST(inline_link_reference_labels_normalize_case_and_whitespace) {
    const LinkReferenceLabels references{" Foo \t\r\n BAR  "};
    require(references.contains("foo bar"), "expected case and whitespace to be normalized");
    require(references.contains("FOO\nbar"), "expected line endings to be normalized");
    require(!references.contains("foobar"), "expected internal whitespace to be significant");
    require(!LinkReferenceLabels{}.contains("foo"), "expected no definitions");
    require(normalize_link_label(" A\t b\n") == "a b", "unexpected normalized label");
}

BLITZ_MD_TEST(inline_link_reference_labels_fold_unicode_case) {
    require(normalize_link_label("\u1e9e") == "ss", "expected capital sharp s to fold to ss");
    require(normalize_link_label("Stra\u00dfe") == "strasse", "expected sharp s to fold to ss");
    require(normalize_link_label("\u00c4 \u0394 \u212a") == "\u00e4 \u03b4 k",
            "expected non-ASCII letters to fold");
    require(normalize_link_label("\U00010400") == "\U00010428", "expected supplementary letters to fold");
    require(normalize_link_label("a\xc3\x28 \xff") == "a\xc3\x28 \xff",
            "expected invalid UTF-8 bytes to be kept");

    const LinkReferenceLabels references{"\u00c4rger", "SS"};
    require(references.contains("\u00e4RGER"), "expected non-ASCII case to be ignored");
    require(references.contains("\u00df"), "expected sharp s to match SS");
    require(!references.contains("\u00e5rger"), "expected different letters to stay distinct");
    check_links("[\u00e4RGER] [x][\u00c4RGER] [\u00df][]", "[\u00e4RGER] [x][\u00c4RGER] [\u00df][]",
                "LTLTL", references);
}

BLITZ_MD_TEST(inline_backslash_escapes_and_entities_in_joined_lines) {
    check_inline(example(14),
        R"(\*not emphasized* \<br/> not a tag \[not a link](/foo) \`not code` 1\. not a list )"
        R"(\* not a list \# not a heading \[foo]: /url "not a reference" )"
        R"(\&ouml; not a character entity)", "TsTsTsTsTsTsTsTsT");
    check_inline(example(15), example(15), "TE");
    check_inline(example(28), "&nbsp &x; &#; &#x; &#87654321; &#abcdef0; &ThisIsNotDefined; &hi?;",
                 "TsTsTsT");
    check_inline(example(37), "&#42;foo&#42; *foo*", "TsE");
    check_inline(example(40), example(40), "T");
    check_inline(example(41), example(41), "T");
    check_links(example(22), example(22), "L");
    check_links(example(32), example(32), "L");
}

BLITZ_MD_TEST(inline_code_spans_take_precedence_over_other_inlines) {
    check_inline(example(327), example(327), "CT");
    check_inline(example(334), "`\u00a0` `  `", "CsC");
    check_inline(example(341), example(341), "TC");
    check_links(example(342), example(342), "TCT");
    check_inline(example(345), example(345), "CT");
}

BLITZ_MD_TEST(inline_emphasis_flanking_rules) {
    check_inline(example(350), example(350), "E");
    check_inline(example(355), example(355), "TE");
    check_inline(example(356), example(356), "TET");
    check_inline(example(370), example(370), "ET");
    for (const int number : {371, 372, 391, 392, 397, 398}) {
        check_inline(example(number), example(number), "T");
    }
    check_inline(example(364), "foo-*(bar)*", "TE");
    check_inline(example(367), "*foo bar *", "TsT");
    check_inline(example(376), "*foo_bar_baz*", "E");
    check_inline(example(377), "*(bar)*.", "ET");
    check_inline(example(378), example(378), "S");
    check_inline(example(381), example(381), "TS");
    check_inline(example(384), "__ foo bar__", "TsT");
    check_inline(example(390), "foo-**(bar)**", "TS");
    check_inline(example(396), example(396), "ST");
    check_inline(example(402), "**foo__bar__baz**", "S");
    check_inline(example(403), "**(bar)**.", "ST");
}

BLITZ_MD_TEST(inline_emphasis_nests_inside_other_emphasis) {
    require_structure(example(373), "E[TE[T]T]");
    check_inline(example(373), "*(foo)*", "E");
    require_structure(example(393), "E[TS[T]T]");
    check_inline(example(393), example(393), "E");
    require_structure(example(399), "E[TS[T]T]");
    check_inline(example(399), "*(**foo**)*", "E");
    require_structure(example(394), "S[TE[T]TsE[T]T]");
    check_inline(example(394),
        "**Gomphocarpus (*Gomphocarpus physocarpus*, syn. *Asclepias physocarpa*)**", "S");
    require_structure(example(395), "S[TE[T]T]");
    check_inline(example(395), example(395), "S");
    require_structure(example(410), "E[TS[T]T]");
    check_inline(example(410), example(410), "E");
    require_structure(example(413), "E[S[T]T]");
    check_inline(example(413), example(413), "E");
    for (const int number : {414, 415}) {
        require_structure(example(number), "E[TS[T]]");
        check_inline(example(number), example(number), "E");
    }
    require_structure(example(416), "TE[S[T]]T");
    check_inline(example(416), example(416), "TET");
    require_structure(example(423), "S[TsT]");
    check_inline(example(423), "**foo bar**", "S");
    for (const int number : {428, 429}) {
        require_structure(example(number), "S[TE[T]T]");
        check_inline(example(number), example(number), "S");
    }
    require_structure(example(431), "S[TE[T]]");
    check_inline(example(431), example(431), "S");
    require_structure(example(432), "S[TE[TS[T]sT]T]");
    check_inline(example(432), "**foo *bar **baz** bim* bop**", "S");
    check_inline(example(438), example(438), "TE");
    check_inline(example(441), example(441), "TS");
}

BLITZ_MD_TEST(inline_emphasis_merges_bold_directly_inside_bold) {
    require_structure(example(425), "S[TS[T]T]");
    check_inline(example(425), "**foo bar baz**", "S");
    require_structure(example(426), "S[S[T]T]");
    check_inline(example(426), "**foo bar**", "S");
    require_structure(example(427), "S[TS[T]]");
    check_inline(example(427), "**foo bar**", "S");
}

BLITZ_MD_TEST(inline_emphasis_around_links_keeps_link_labels) {
    require_structure(example(404), "E[TL[T]]");
    check_links(example(404), example(404), "E");
    require_structure(example(422), "S[TL[T]]");
    check_links(example(422), example(422), "S");
    require_structure(example(419), "E[TL[E[T]]]");
    check_links(example(419), example(419), "E");
    require_structure(example(433), "S[TL[E[T]]]");
    check_links(example(433), example(433), "S");
    check_links(example(473), example(473), "TL");
    check_links(example(474), example(474), "TL");
}

BLITZ_MD_TEST(inline_emphasis_leaves_unmatched_delimiters_as_text) {
    check_inline(example(444), example(444), "TS");
    check_inline(example(445), example(445), "TE");
    check_inline(example(446), example(446), "ST");
    check_inline(example(447), example(447), "ET");
    check_inline(example(449), R"(foo *\_*)", "TE");
    check_inline(example(452), R"(foo **\_**)", "TS");
    check_inline(example(454), "_*foo*", "TE");
    check_inline(example(455), "*foo*_", "ET");
    check_inline(example(456), "_**foo**", "TS");
    check_inline(example(457), "___*foo*", "TE");
    check_inline(example(458), "**foo**_", "ST");
    check_inline(example(459), "*foo*___", "ET");
    check_inline(example(471), example(471), "TS");
    check_inline(example(472), example(472), "TE");
}

BLITZ_MD_TEST(inline_emphasis_yields_to_html_and_autolinks) {
    for (const int number : {475, 476, 477, 480, 481}) {
        check_inline(example(number), example(number), "TV");
    }
}

BLITZ_MD_TEST(inline_autolinks_accept_any_scheme) {
    for (const int number : {595, 596, 599, 600, 601}) {
        check_inline(example(number), example(number), "V");
    }
    for (const int number : {607, 610, 611, 612}) {
        check_inline(example(number), example(number), "T");
    }
}

BLITZ_MD_TEST(inline_raw_html_tags_and_non_tags) {
    check_inline(example(613), example(613), "VVV");
    check_inline(example(614), example(614), "VV");
    check_inline(example(617), example(617), "TV");
    check_inline(example(618), example(618), "T");
    check_inline(example(621), "< a>< foo><bar/ > <foo bar=baz bim!bop />", "TsTsTsT");
    check_inline(example(623), example(623), "VV");
}

BLITZ_MD_TEST(inline_hard_breaks_inside_emphasis) {
    for (const int number : {638, 639}) {
        require_structure(example(number), "E[ThT]");
        check_inline(example(number), "*foo\\\nbar*", "E");
    }
}

BLITZ_MD_TEST(inline_textual_content_is_kept) {
    check_inline(example(651), example(651), "T");
}
