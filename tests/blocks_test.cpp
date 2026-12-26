#include "commonmark_corpus.hpp"
#include "document_equivalence.hpp"
#include "formatting/blocks.hpp"
#include "matching/blocks.hpp"
#include "test_runner.hpp"

namespace {

using namespace blitz_md;
using blitz_md::test::corpus;
using blitz_md::test::require;

std::string format(const Document& document) {
    BufferOutput output;
    format_document(document, output);
    return output.bytes();
}

void match(Document& document) {
    const auto error = match_blocks(document);
    require(!error, "unexpected match error: " + error.value_or(""));
}

// One letter per top-level block, in the order of the Block alternatives.
std::string block_kinds(const Document& document) {
    constexpr char kinds[] = {'P', 'H', 'T', 'C', 'Q', 'L', 'X', 'M', 'R', 'F'};
    static_assert(sizeof(kinds) == std::variant_size_v<Block>);
    std::string result;
    for (const auto& block : document.blocks) {
        result += kinds[block.index()];
    }
    return result;
}

// Writes control characters and non-ASCII bytes as escapes, for failure messages.
std::string escaped(std::string_view bytes) {
    constexpr char digits[] = "0123456789ABCDEF";
    std::string result;
    for (const char byte : bytes) {
        const auto value = static_cast<unsigned char>(byte);
        if (byte == '\n') {
            result += "\\n";
        } else if (byte == '\r') {
            result += "\\r";
        } else if (byte == '\t') {
            result += "\\t";
        } else if (byte == '\\') {
            result += "\\\\";
        } else if (value < 0x20 || value >= 0x7F) {
            result += "\\x";
            result += digits[value >> 4];
            result += digits[value & 0xF];
        } else {
            result += byte;
        }
    }
    return result;
}

// Checks the matched structure, the formatted bytes, the equivalence of the
// input and output documents, and that formatting the output changes nothing.
// Every failure message starts with the label, which defaults to the source.
void check_document(std::string_view source, std::string_view expected, std::string_view kinds,
                    std::string_view label = {}) {
    const std::string prefix =
        (label.empty() ? "document \"" + escaped(source) + "\"" : std::string(label)) + ": ";

    Document input{std::string(source)};
    const auto error = match_blocks(input);
    require(!error, prefix + "unexpected match error: " + error.value_or(""));
    const auto matched = block_kinds(input);
    require(matched == kinds, prefix + "unexpected block structure: " + matched);

    Document output{format(input)};
    require(output.input == expected, prefix + "unexpected formatted bytes: " + escaped(output.input));

    const auto output_error = match_blocks(output);
    require(!output_error, prefix + "unexpected match error in the output: " + output_error.value_or(""));
    const auto mismatch = document_difference(input, output);
    require(!mismatch, prefix + mismatch.value_or(""));
    require(format(output) == output.input, prefix + "formatting again changed the output");
}

void check_example(int number, std::string_view expected, std::string_view kinds) {
    const auto label = "example " + std::to_string(number);
    check_document(corpus.get_example(number).markdown, expected, kinds, label);
}

void check_unchanged_examples(std::initializer_list<int> numbers, std::string_view kinds) {
    for (const int number : numbers) {
        const auto& source = corpus.get_example(number).markdown;
        check_document(source, source, kinds, "example " + std::to_string(number));
    }
}

const CodeFence& fence_of(const Document& document, std::size_t index) {
    const auto& code = std::get<CodeBlock>(document.blocks[index]);
    require(code.fence.has_value(), "expected fenced code");
    return *code.fence;
}

} // namespace

BLITZ_MD_TEST(blocks_tabs_outside_containers) {
    check_example(1, "    foo\tbaz\t\tbim\n", "C");
    check_example(2, "    foo\tbaz\t\tbim\n", "C");
    check_unchanged_examples({3}, "C");
    check_example(8, "    foo\n    bar\n", "C");
    check_example(10, "# Foo\n", "H");
    check_example(11, "***\n", "T");
}

BLITZ_MD_TEST(blocks_thematic_breaks_are_written_as_asterisks) {
    check_example(43, "***\n\n***\n\n***\n", "TTT");
    check_unchanged_examples({44, 45}, "P");
    check_unchanged_examples({55}, "PPP");
    check_example(46, "-- ** __\n", "P");
    check_example(47, "***\n\n***\n\n***\n", "TTT");
    check_unchanged_examples({48}, "C");
    check_example(49, "Foo ***\n", "P");
    for (const int number : {50, 51, 52, 53, 54}) {
        check_example(number, "***\n", "T");
    }
    check_example(56, "*-*\n", "P");
    check_example(58, "Foo\n\n***\n\nbar\n", "PTP");
    check_example(59, "## Foo\n\nbar\n", "HP");
}

BLITZ_MD_TEST(blocks_atx_headings_use_one_space_and_no_closing_hashes) {
    check_example(62, "# foo\n\n## foo\n\n### foo\n\n#### foo\n\n##### foo\n\n###### foo\n", "HHHHHH");
    check_unchanged_examples({63, 65}, "P");
    check_unchanged_examples({64}, "PP");
    check_unchanged_examples({66, 74, 75}, "H");
    check_example(67, "# foo\n", "H");
    check_example(68, "### foo\n\n## foo\n\n# foo\n", "HHH");
    check_unchanged_examples({69}, "C");
    check_example(70, "foo # bar\n", "P");
    check_example(71, "## foo\n\n### bar\n", "HH");
    check_example(72, "# foo\n\n##### foo\n", "HH");
    check_example(73, "### foo\n", "H");
    check_example(76, "### foo \\###\n\n## foo #\\##\n\n# foo \\#\n", "HHH");
    check_example(77, "***\n\n## foo\n\n***\n", "THT");
    check_example(78, "Foo bar\n\n# baz\n\nBar foo\n", "PHP");
    check_example(79, "##\n\n#\n\n###\n", "HHH");
}

BLITZ_MD_TEST(blocks_setext_headings_become_atx_headings) {
    check_example(80, "# Foo *bar*\n\n## Foo *bar*\n", "HH");
    check_example(81, "# Foo *bar baz*\n", "H");
    check_example(82, "# Foo *bar baz*\n", "H");
    check_example(83, "## Foo\n\n# Foo\n", "HH");
    check_example(84, "## Foo\n\n## Foo\n\n# Foo\n", "HHH");
    check_example(85, "    Foo\n    ---\n\n    Foo\n\n***\n", "CT");
    check_example(86, "## Foo\n", "H");
    check_example(87, "Foo ---\n", "P");
    check_example(88, "Foo = =\n\nFoo\n\n***\n", "PPT");
    check_example(89, "## Foo\n", "H");
    check_example(90, "## Foo\\\n", "H");
    check_example(91, "## `Foo\n\n`\n\n## <a title=\"a lot\n\nof dashes\"/>\n", "HPHP");
    check_example(95, "## Foo Bar\n", "H");
    check_example(97, "====\n", "P");
    check_example(100, "    foo\n\n***\n", "CT");
    check_example(102, "## \\> foo\n", "H");
    check_example(103, "Foo\n\n## bar\n\nbaz\n", "PHP");
    check_example(104, "Foo bar\n\n***\n\nbaz\n", "PTP");
    check_example(105, "Foo bar\n\n***\n\nbaz\n", "PTP");
    check_example(106, "Foo bar \\--- baz\n", "P");
}

BLITZ_MD_TEST(blocks_headings_write_line_breaks_as_spaces) {
    check_document("Title\\\nSubtitle\n===\n", "# Title Subtitle\n", "H");
    check_document("Title  \nSubtitle\n---\n", "## Title Subtitle\n", "H");
    check_document("Title\\\n   Subtitle\n---\n", "## Title Subtitle\n", "H");
    check_document("Title\\\n    Subtitle\n===\n", "# Title Subtitle\n", "H");
    check_document("Title\\  \nSubtitle\n===\n", "# Title\\ Subtitle\n", "H");
    check_document("Title\\\r\nSubtitle\r\n===\r\n", "# Title Subtitle\n", "H");
    check_document("> - Title\\\n>   Subtitle\n>   ---\n", "> - ## Title Subtitle\n", "Q");

    check_document("Use `a\nb` now\n===\n", "# Use `a b` now\n", "H");
    check_document("Use `a\n  b` now\n===\n", "# Use `a   b` now\n", "H");
    check_document("[link](/url\n\"title\")\n===\n", "# [link](/url \"title\")\n", "H");
    check_document("![image](/url\n  'title')\n---\n", "## ![image](/url   'title')\n", "H");
    check_document("Tag <span\nclass=\"x\">\n===\n", "# Tag <span class=\"x\">\n", "H");

    check_document("*a\\\nb* **c  \nd**\n===\n", "# *a b* **c d**\n", "H");
    check_document("[a\\\nb](/url) ![c  \nd](/img)\n===\n", "# [a b](/url) ![c d](/img)\n", "H");
    check_document("[a  \nb]\n===\n\n[a b]: /url\n", "# [a b]\n\n[a b]: /url\n", "HR");

    check_document("Title\\\nSubtitle\n", "Title\\\nSubtitle\n", "P");
}

// Known limitation: the label of a shortcut reference is kept as written so it
// names the same definition, so a backslash hard break in it stays a backslash.
BLITZ_MD_TEST(blocks_headings_keep_backslash_in_shortcut_reference_label) {
    Document input{"[a\\\nb]\n===\n\n[a\\ b]: /url\n"};
    match(input);
    Document output{format(input)};
    require(output.input == "# [a\\ b]\n\n[a\\ b]: /url\n",
            "unexpected formatted bytes: " + escaped(output.input));

    match(output);
    const auto& heading = std::get<Heading>(output.blocks[0]);
    require(heading.children.size() == 1 && std::holds_alternative<Link>(heading.children[0]),
            "expected the shortcut reference to resolve to a link");
    require(format(output) == output.input, "formatting again changed the output");
}

BLITZ_MD_TEST(blocks_front_matter_takes_precedence_over_breaks_and_headings) {
    check_example(96, "---\nFoo\n---\n\n## Bar\n\nBaz\n", "FHP");
    check_unchanged_examples({98}, "F");
}

BLITZ_MD_TEST(blocks_indented_code_keeps_content) {
    check_unchanged_examples({107, 112, 116, 118}, "C");
    check_example(111, "    chunk1\n\n    chunk2\n\n\n\n    chunk3\n", "C");
    check_example(113, "Foo bar\n", "P");
    check_example(114, "    foo\n\nbar\n", "CP");
    check_example(115, "# Heading\n\n    foo\n\n## Heading\n\n    foo\n\n***\n", "HCHCT");
    check_example(117, "    foo\n", "C");
    check_document("    a\t\n\t\tb\n  \t c\n", "    a\t\n    \tb\n     c\n", "C");
    check_document("    code", "    code\n", "C");
}

BLITZ_MD_TEST(blocks_fenced_code_keeps_fences_info_and_content) {
    check_unchanged_examples({119, 120, 122, 123, 124, 125, 129, 130, 142, 143, 144, 146, 147},
                             "C");
    check_unchanged_examples({121}, "P");
    check_example(131, "```\naaa\naaa\n```\n", "C");
    check_example(132, "```\naaa\naaa\naaa\n```\n", "C");
    check_example(133, "```\naaa\n aaa\naaa\n```\n", "C");
    check_unchanged_examples({134}, "C");
    check_example(135, "```\naaa\n```\n", "C");
    check_example(136, "```\naaa\n```\n", "C");
    check_example(138, "``` ``` aaa\n", "P");
    check_example(140, "foo\n\n```\nbar\n```\n\nbaz\n", "PCP");
    check_example(141, "## foo\n\n~~~\nbar\n~~~\n\n# baz\n", "HCH");
    check_example(145, "``` aa ``` foo\n", "P");

    constexpr std::string_view attributes = "```python title=\"app.py\" {.numberLines}\nx = 1\n```\n";
    check_document(attributes, attributes, "C");
    constexpr std::string_view spaced_info = "~~~  ruby\t \n\tdef\t\n~~~\n";
    check_document(spaced_info, spaced_info, "C");
    check_document("  ```\n\tx\n   y\n  ```\n", "```\n  x\n y\n```\n", "C");

    Document document{"``` c\ncode\n````  \n"};
    match(document);
    const auto& fence = fence_of(document, 0);
    require(fence.opening == "```" && fence.info == " c" && fence.closing == "````",
            "expected the fence, info string, and closing fence as written");
}

BLITZ_MD_TEST(blocks_fenced_code_open_at_eof_gets_a_closing_fence) {
    check_example(126, "```\n```\n", "C");
    check_example(127, "`````\n\n```\naaa\n`````\n", "C");
    check_example(137, "```\naaa\n    ```\n```\n", "C");
    check_example(139, "~~~~~~\naaa\n~~~ ~~\n~~~~~~\n", "C");
    check_document("~~~~ sh\necho", "~~~~ sh\necho\n~~~~\n", "C");
    check_document("# a\n```js\n", "# a\n\n```js\n```\n", "HC");

    Document document{"```js\ncode\n"};
    match(document);
    require(fence_of(document, 0).closing.empty(), "an open fence has no closing fence");
}

BLITZ_MD_TEST(blocks_html_blocks_are_copied_as_written) {
    // Kind 1.
    check_example(169, "<pre language=\"haskell\"><code>\nimport Text.HTML.TagSoup\n\n"
                       "main :: IO ()\nmain = print $ parseTags tags\n</code></pre>\n\nokay\n", "MP");
    check_example(170, "<script type=\"text/javascript\">\n// JavaScript example\n\n"
                       "document.getElementById(\"demo\").innerHTML = \"Hello JavaScript!\";\n"
                       "</script>\n\nokay\n", "MP");
    check_example(172, "<style\n  type=\"text/css\">\nh1 {color:red;}\n\np {color:blue;}\n"
                       "</style>\n\nokay\n", "MP");
    check_unchanged_examples({171, 173}, "M");
    check_example(176, "<style>p{color:red;}</style>\n\n*foo*\n", "MP");
    check_unchanged_examples({178}, "M");
    // Kinds 2 to 5.
    check_example(177, "<!-- foo -->*bar*\n\n*baz*\n", "MP");
    check_example(179, "<!-- Foo\n\nbar\n   baz -->\n\nokay\n", "MP");
    check_example(180, "<?php\n\n  echo '>';\n\n?>\n\nokay\n", "MP");
    check_unchanged_examples({181}, "M");
    check_example(182, "<![CDATA[\nfunction matchwo(a,b)\n{\n  if (a < b && a < 0) then {\n"
                       "    return 1;\n\n  } else {\n\n    return 0;\n  }\n}\n]]>\n\nokay\n", "MP");
    // Kind 6.
    check_example(148, "<table><tr><td>\n<pre>\n**Hello**,\n\n*world*. </pre>\n\n"
                       "</td></tr></table>\n", "MPM");
    check_unchanged_examples({149}, "MP");
    check_unchanged_examples({150, 151, 153, 154, 156, 157, 158, 159, 160, 161, 186, 189}, "M");
    check_unchanged_examples({152, 188}, "MPM");
    check_unchanged_examples({155}, "MP");
    check_example(185, "Foo\n\n<div>\nbar\n</div>\n", "PM");
    check_unchanged_examples({190}, "MMMMM");
    check_unchanged_examples({191}, "MMCMM");
    check_unchanged_examples({183, 184}, "MC");
    // Kind 7.
    check_unchanged_examples({162, 163, 164, 165, 166}, "M");
    check_unchanged_examples({167}, "MPM");
    check_unchanged_examples({168}, "P");
    check_example(187, "Foo <a href=\"bar\"> baz\n", "P");

    check_document("<div>  \r\n  text\t\r\n", "<div>  \n  text\t\n", "M");
    check_document("<!-- a  \n\n  \nb -->  \nc\n", "<!-- a  \n\n  \nb -->  \n\nc\n", "MP");
    check_document("<pre-x>\nfoo\n", "<pre-x>\nfoo\n", "M");
    check_document("</pre>\nfoo\n", "</pre> foo\n", "P");
}

BLITZ_MD_TEST(blocks_link_reference_definitions_are_copied_as_written) {
    check_unchanged_examples({192, 193, 194, 195, 196, 198, 200, 202, 205, 206}, "RP");
    check_unchanged_examples({197}, "PPP");
    check_unchanged_examples({199, 201}, "PP");
    check_unchanged_examples({203}, "PR");
    check_example(204, "[foo]\n\n[foo]: first\n\n[foo]: second\n", "PRR");
    check_unchanged_examples({207}, "R");
    check_example(208, "[\nfoo\n]: /url\n\nbar\n", "RP");
    check_unchanged_examples({209}, "P");
    check_example(210, "[foo]: /url\n\n\"title\" ok\n", "RP");
    check_unchanged_examples({211}, "CP");
    check_unchanged_examples({212}, "CP");
    check_example(213, "Foo [bar]: /baz\n\n[bar]\n", "PP");
    check_example(215, "[foo]: /url\n\n# bar\n\n[foo]\n", "RHP");
    check_example(216, "[foo]: /url\n\n=== [foo]\n", "RP");
    check_example(217, "[foo]: /foo-url \"foo\"\n\n[bar]: /bar-url\n  \"bar\"\n\n[baz]: /baz-url\n\n"
                       "[foo], [bar], [baz]\n", "RRRP");

    check_document("[a]: /u\n---\n", "[a]: /u\n\n***\n", "RT");
    check_document("[a]: /u\nb\n---\n", "[a]: /u\n\n## b\n", "RH");
    check_document("[a]:\t</my url> (t)  \r\n[b]: /v 'x' y\n",
                   "[a]:\t</my url> (t)  \n\n[b]: /v 'x' y\n", "RP");
    check_document("[a]: /u (t(x))\n", "[a]: /u (t(x))\n", "P");
    check_document("[]: /u\n", "[]: /u\n", "P");
}

BLITZ_MD_TEST(blocks_paragraphs_and_blank_lines) {
    check_unchanged_examples({219}, "PP");
    check_example(220, "aaa bbb\n\nccc ddd\n", "PP");
    check_example(221, "aaa\n\nbbb\n", "PP");
    for (const int number : {222, 224}) {
        check_example(number, "aaa bbb\n", "P");
    }
    check_example(223, "aaa bbb ccc\n", "P");
    check_example(225, "    aaa\n\nbbb\n", "CP");
    check_example(226, "aaa\\\nbbb\n", "P");
    check_example(227, "aaa\n\n# aaa\n", "PH");
}

BLITZ_MD_TEST(blocks_whitespace_after_hard_breaks) {
    check_document("foo  \n    # bar\n", "foo\\\n    # bar\n", "P");
    check_document("foo\\\n\t# bar\n", "foo\\\n\t# bar\n", "P");
    check_document("foo\\\n      bar\n", "foo\\\n      bar\n", "P");
    check_document("foo  \n   bar\n", "foo\\\nbar\n", "P");
    check_document("foo\\\n \tbar\n", "foo\\\n \tbar\n", "P");
    check_document("foo\\\n  `x`\n", "foo\\\n`x`\n", "P");
    check_example(633, "foo\\\nbaz\n", "P");
    check_example(636, "foo\\\n     bar\n", "P");
}

// Joined lines, added container prefixes, and added blank lines can move text
// to where it would start a block, so the deciding character is escaped.
BLITZ_MD_TEST(blocks_text_that_would_start_a_block_is_escaped) {
    check_document("foo\\\n1.\na\n", "foo\\\n1\\. a\n", "P");
    check_document("foo\\\n1)\na\n", "foo\\\n1\\) a\n", "P");
    check_document("foo\\\n+\na\n", "foo\\\n\\+ a\n", "P");
    check_document("foo\\\n*\na\n", "foo\\\n\\* a\n", "P");
    check_document("foo  \n001.\na\n", "foo\\\n001\\. a\n", "P");
    check_document("foo\\\n*\n*\n*\n", "foo\\\n\\* * *\n", "P");
    check_document("_\n_\n_\n", "\\_ _ _\n", "P");
    check_document("> a\nb\\\n=\n", "> a b\\\n> \\=\n", "Q");
    check_document("> a\nb\\\n==  \n", "> a b\\\n> \\==\n", "Q");
    check_document("> a\nb\\\n--\n", "> a b\\\n> \\--\n", "Q");
    check_document("[r]: /u\n2) x\n", "[r]: /u\n\n2\\) x\n", "RP");
    check_document("[r]: /u\n-\n", "[r]: /u\n\n\\-\n", "RP");
    check_document("[r]: /u\n*\n", "[r]: /u\n\n\\*\n", "RP");
    check_document("[r]: /u\n1.\n", "[r]: /u\n\n1\\.\n", "RP");
}

BLITZ_MD_TEST(blocks_text_after_hard_breaks_in_containers_is_escaped) {
    check_document("> foo\\\n> 1.\n> a\n", "> foo\\\n> 1\\. a\n", "Q");
    check_document("> foo\\\n> +\n> a\n", "> foo\\\n> \\+ a\n", "Q");
    check_document("- foo\\\n  1)\n  a\n", "- foo\\\n  1\\) a\n", "L");
    check_document("- foo\\\n  *\n  a\n", "- foo\\\n  \\* a\n", "L");
    check_document("- _\n  _\n  _\n", "- \\_ _ _\n", "L");
}

BLITZ_MD_TEST(blocks_text_that_would_not_start_a_block_is_not_escaped) {
    check_document("foo\n1.\na\n", "foo 1. a\n", "P");
    check_document("foo\\\n2. a\n", "foo\\\n2. a\n", "P");
    check_document("foo\\\n1.a\n", "foo\\\n1.a\n", "P");
    check_document("foo\\\n1234567890.\na\n", "foo\\\n1234567890. a\n", "P");
    check_document("foo\\\n-a\n", "foo\\\n-a\n", "P");
    check_document("foo\\\n_ _\n", "foo\\\n_ _\n", "P");
    check_document("foo\\\n= a\n", "foo\\\n= a\n", "P");
    check_document("a\n_\n_\n", "a _ _\n", "P");
    check_document("[r]: /u\n= x\n", "[r]: /u\n\n= x\n", "RP");
    check_document("foo\\\n    1. a\n", "foo\\\n    1. a\n", "P");
    check_document("foo\\\n    -\n", "foo\\\n    -\n", "P");
}

// A reference label rewritten to its source spelling keeps its source lines,
// which have the meaning they had in the source.
BLITZ_MD_TEST(blocks_rewritten_reference_labels_are_not_escaped) {
    check_document("[foo\\\n1.\na][]\n\n[foo\\ 1. a]: /u\n",
                   "[foo\\\n1.\na][]\n\n[foo\\ 1. a]: /u\n", "PR");
    check_document("[foo\\\n1.\na]\n\n[foo\\ 1. a]: /u\n",
                   "[foo\\\n1.\na]\n\n[foo\\ 1. a]: /u\n", "PR");
    check_document("[a\n      - x\\\n1.\nc][]\n\n[a - x\\ 1. c]: /u\n",
                   "[a\n      - x\\\n1.\nc][]\n\n[a - x\\ 1. c]: /u\n", "PR");
}

BLITZ_MD_TEST(blocks_escapes_in_the_source_are_not_doubled) {
    check_document("foo\\\n1\\.\na\n", "foo\\\n1\\. a\n", "P");
    check_document("foo\\\n\\+\na\n", "foo\\\n\\+ a\n", "P");
    check_document("\\_\n_\n_\n", "\\_ _ _\n", "P");
    check_document("[r]: /u\n2\\) x\n", "[r]: /u\n\n2\\) x\n", "RP");
    check_document("Learn C \\#\n===\n", "# Learn C \\#\n", "H");
    check_document("# Learn C \\#\n", "# Learn C \\#\n", "H");
}

BLITZ_MD_TEST(blocks_heading_hashes_that_would_close_the_heading_are_escaped) {
    check_document("Learn C #\n===\n", "# Learn C \\#\n", "H");
    check_document("Title ##\n---\n", "## Title \\##\n", "H");
    check_document("Title ##\n===\n", "# Title \\##\n", "H");
    check_document("Title\\\n##x #\n===\n", "# Title ##x \\#\n", "H");
    check_document("Learn C#\n===\n", "# Learn C#\n", "H");
    check_document("# Learn C#\n", "# Learn C#\n", "H");
    check_document("Title `#`\n===\n", "# Title `#`\n", "H");
}

BLITZ_MD_TEST(blocks_line_endings_are_written_as_lf) {
    check_document("# a\r\n\r\nb  \r\nc `d\r\ne`\r\n\r\n```\r\nx\r\n```\r\n",
                   "# a\n\nb\\\nc `d\ne`\n\n```\nx\n```\n", "HPC");
    check_document("# a\r\rb\rc\r\r    x\r    y\r", "# a\n\nb c\n\n    x\n    y\n", "HPC");
    check_document("a\r\n\r\r\n\nb\r", "a\n\nb\n", "PP");
}

BLITZ_MD_TEST(blocks_byte_order_mark_is_removed) {
    check_document("\xEF\xBB\xBF# a\n", "# a\n", "H");
    check_document("\xEF\xBB\xBF---\na: 1\n---\n", "---\na: 1\n---\n", "F");
    check_document("\xEF\xBB\xBF", "", "");
    check_document("a\xEF\xBB\xBF\n", "a\xEF\xBB\xBF\n", "P");
}

BLITZ_MD_TEST(blocks_nul_bytes_are_errors) {
    Document document{std::string("# a\n\0b\n", 7)};
    const auto error = match_blocks(document);
    require(error == "input contains a NUL byte", "expected the NUL byte to be reported");
    require(document.blocks.empty(), "an input with an error has no blocks");
}

BLITZ_MD_TEST(blocks_whitespace_only_input_is_empty) {
    check_document("", "", "");
    check_document(" \t\n\r\n  \r\n\t", "", "");
    check_document("\n\n\n# a\n\n\n\nb\n\n\n", "# a\n\nb\n", "HP");
    check_document("a", "a\n", "P");
}

BLITZ_MD_TEST(blocks_front_matter_is_copied_as_written) {
    check_document("---\ntitle: a  \n\nlist:\n  - b\n---\n# c\n",
                   "---\ntitle: a  \n\nlist:\n  - b\n---\n\n# c\n", "FH");
    check_document("---\r\ntitle: a\r\n...\r\n\r\n\r\nb\r\n", "---\ntitle: a\n...\n\nb\n", "FP");
    check_document("---\ntitle: a\n", "***\n\ntitle: a\n", "TP");
    check_document("---\ntitle: a\n--- \n", "***\n\n## title: a\n", "TH");
    check_document("--- \na\n---\n", "***\n\n## a\n", "TH");
    check_document("\n---\na\n---\n", "***\n\n## a\n", "TH");
    check_document("# a\n---\nb\n---\n", "# a\n\n***\n\n## b\n", "HTH");
    check_document("---\na: 1\n---", "---\na: 1\n---\n", "F");
    check_document("---\na\n...", "---\na\n...\n", "F");
    check_document("---\r\na\r\n---", "---\na\n---\n", "F");
}

BLITZ_MD_TEST(blocks_last_line_without_line_ending) {
    check_document("<div>\n  a  ", "<div>\n  a  \n", "M");
    check_document("<!-- a -->", "<!-- a -->\n", "M");
    check_document("[a]: /u", "[a]: /u\n", "R");
    check_document("[a]: /u\n  't'", "[a]: /u\n  't'\n", "R");
    check_document("# a", "# a\n", "H");
    check_document("***", "***\n", "T");
}

BLITZ_MD_TEST(blocks_precedence_of_list_items_over_code_spans) {
    check_unchanged_examples({42}, "L");
}

BLITZ_MD_TEST(blocks_byte_output_writes_container_prefixes) {
    BufferOutput output;
    output.push_prefix("> ", "> ");
    output.write("a\\\n");
    output.push_prefix("10. ", "    ");
    output.write("b\n\n");
    output.write("c `d\ne`\n");
    output.pop_prefix();
    output.push_prefix("- ", "  ");
    output.write("\n");
    output.pop_prefix();
    output.pop_prefix();
    output.write("f\n");
    require(output.bytes() == "> a\\\n> 10. b\n>\n>     c `d\n>     e`\n> -\nf\n",
            "unexpected prefixed bytes: " + escaped(output.bytes()));
}

BLITZ_MD_TEST(blocks_tabs_inside_containers) {
    check_example(4, "- foo\n\n  bar\n", "L");
    check_example(5, "- foo\n\n        bar\n", "L");
    check_example(6, ">       foo\n", "Q");
    check_example(7, "-       foo\n", "L");
    check_example(9, "- foo\n  - bar\n    - baz\n", "L");
}

BLITZ_MD_TEST(blocks_blockquotes_start_each_line_with_a_marker) {
    for (const int number : {228, 229, 230, 232}) {
        check_example(number, "> # Foo\n>\n> bar baz\n", "Q");
    }
    check_unchanged_examples({231}, "C");
    check_example(233, "> bar baz foo\n", "Q");
    check_example(234, "> foo\n\n***\n", "QT");
    check_example(235, "> - foo\n\n- bar\n", "QL");
    check_example(236, ">     foo\n\n    bar\n", "QC");
    check_example(238, "> foo - bar\n", "Q");
    check_unchanged_examples({239}, "Q");
    check_example(240, ">\n", "Q");
    check_example(241, "> foo\n", "Q");
    check_unchanged_examples({242}, "QQ");
    check_example(243, "> foo bar\n", "Q");
    check_unchanged_examples({244}, "Q");
    check_example(245, "foo\n\n> bar\n", "PQ");
    check_example(246, "> aaa\n\n***\n\n> bbb\n", "QTQ");
    check_example(247, "> bar baz\n", "Q");
    check_unchanged_examples({248}, "QP");
    check_example(249, "> bar\n\nbaz\n", "QP");
    check_example(250, "> > > foo bar\n", "Q");
    check_example(251, "> > > foo bar baz\n", "Q");
    check_example(252, ">     code\n\n> not code\n", "QQ");
    check_example(259, "> > 1. one\n> >\n> >    two\n", "Q");
    check_example(260, "> > - one\n> >\n> > two\n", "Q");
}

BLITZ_MD_TEST(blocks_nested_blockquotes_and_lists) {
    check_document("> > a\n>\n> - b\n>\n>   > c\n>   d\n", "> > a\n>\n> - b\n>\n>   > c d\n", "Q");
    check_example(254,
        "1. A paragraph with two lines.\n\n       indented code\n\n   > A block quote.\n", "L");
    check_example(292, "> 1. > Blockquote continued here.\n", "Q");
    check_example(293, "> 1. > Blockquote continued here.\n", "Q");
    check_unchanged_examples({294, 298}, "L");
    check_example(299, "1. -\n     2. foo\n", "L");
    check_example(320, "- a\n  > b\n- c\n", "L");
    check_unchanged_examples({321}, "L");
    check_unchanged_examples({256}, "L");
    check_example(263, "1. foo\n\n   ```\n   bar\n   ```\n\n   baz\n\n   > bam\n", "L");
    check_document("- a\n\n  b\n- c\n", "- a\n\n  b\n\n- c\n", "L");
    check_document("> - a\n>\n> - b\n", "> - a\n>\n> - b\n", "Q");
}

BLITZ_MD_TEST(blocks_list_items_align_content_with_the_marker) {
    check_example(253, "A paragraph with two lines.\n\n    indented code\n\n> A block quote.\n",
                  "PCQ");
    check_unchanged_examples({272}, "CPC");
    check_example(275, "foo\n\nbar\n", "PP");
    check_example(255, "- one\n\ntwo\n", "LP");
    check_example(258, "- one\n\n  two\n", "L");
    check_unchanged_examples({261}, "PP");
    check_example(262, "- foo\n\n  bar\n", "L");
    check_unchanged_examples({264, 270}, "L");
    check_unchanged_examples({265, 267}, "L");
    check_unchanged_examples({266, 269}, "P");
    check_example(268, "3. ok\n", "L");
    check_example(271, "10. foo\n\n        bar\n", "L");
    check_unchanged_examples({273, 274}, "L");
    check_example(276, "- foo\n\nbar\n", "LP");
    check_example(277, "- foo\n\n  bar\n", "L");
    check_example(278, "- foo\n- ```\n  bar\n  ```\n-     baz\n", "L");
    check_example(279, "- foo\n", "L");
    check_example(280, "-\n\nfoo\n", "LP");
    check_unchanged_examples({281, 283}, "L");
    check_example(282, "- foo\n-\n- bar\n", "L");
    check_example(284, "-\n", "L");
    check_example(285, "foo *\n\nfoo 1.\n", "PP");
    for (const int number : {286, 287, 288, 290}) {
        check_example(number,
            "1. A paragraph with two lines.\n\n       indented code\n\n   > A block quote.\n", "L");
    }
    check_unchanged_examples({289}, "C");
    check_example(291, "1. A paragraph with two lines.\n", "L");
    check_example(295, "- foo\n- bar\n- baz\n- boo\n", "L");
    check_example(296, "10. foo\n    - bar\n", "L");
    check_example(297, "10. foo\n\n- bar\n", "LL");
    check_example(300, "- # Foo\n- ## Bar\n  baz\n", "L");
    check_document("-\t\n\t </div>\n", "-\n     </div>\n", "L");
    check_document("-\n   [a]: /u\n", "-\n   [a]: /u\n", "L");
    check_document("1. a\n2.\n    <div>\n", "1. a\n2.\n    <div>\n", "L");
}

BLITZ_MD_TEST(blocks_lists_stay_tight_or_loose) {
    check_example(325, "- foo\n\n  - bar\n\n  baz\n", "L");
    check_example(326, "- a\n\n  - b\n  - c\n\n- d\n\n  - e\n  - f\n", "L");
    check_example(306, "- foo\n\n- bar\n\n- baz\n", "L");
    check_example(307, "- foo\n  - bar\n    - baz\n\n      bim\n", "L");
    check_example(314, "- a\n\n- b\n\n- c\n", "L");
    check_example(315, "- a\n\n-\n\n- c\n", "L");
    check_example(316, "- a\n\n- b\n\n  c\n\n- d\n", "L");
    check_example(317, "- a\n\n- b\n\n  [ref]: /url\n\n- d\n", "L");
    check_unchanged_examples({318, 319, 322, 323, 324}, "L");
    check_example(310, "- a\n- b\n- c\n- d\n- e\n- f\n- g\n", "L");
    check_example(311, "1. a\n\n2. b\n\n3. c\n", "L");
    check_example(312, "- a\n- b\n- c\n- d - e\n", "L");

    Document document{"- a\n- b\n\n- c\n"};
    match(document);
    const auto& list = std::get<List>(document.blocks.front());
    require(!list.tight && list.items.size() == 3, "expected one loose list with three items");
}

BLITZ_MD_TEST(blocks_tight_items_stay_tight_around_headings_breaks_and_separators) {
    check_document("- a\n  # b\n- c\n", "- a\n  # b\n- c\n", "L");
    check_document("- a\n  ___\n- b\n", "- a\n  ***\n- b\n", "L");
    check_document("- a\n  - b\n  + c\n- d\n", "- a\n  - b\n  <!-- -->\n  - c\n- d\n", "L");
    check_document("1. a\n   1) b\n   1. c\n", "1. a\n   1. b\n   <!-- -->\n   1. c\n", "L");
    check_document("* a\n\n  ***\n* b\n", "- a\n\n  ***\n\n- b\n", "L");
}

BLITZ_MD_TEST(blocks_lists_split_by_a_marker_change_stay_separate) {
    check_example(301, "- foo\n- bar\n\n<!-- -->\n\n- baz\n", "LL");
    check_example(302, "1. foo\n2. bar\n\n<!-- -->\n\n3. baz\n", "LL");
    check_unchanged_examples({308}, "LML");
    check_document("1) a\n2. b\n", "1. a\n\n<!-- -->\n\n2. b\n", "LL");
    check_document("- a\n1. b\n", "- a\n\n1. b\n", "LL");
    check_document("- a\n  - b\n\n<!-- -->\n\n- c\n", "- a\n  - b\n\n<!-- -->\n\n- c\n", "LML");
    check_document("- a\n\n  - b\n  + c\n", "- a\n\n  - b\n\n  <!-- -->\n\n  - c\n", "L");
    check_document("> - a\n> + b\n", "> - a\n>\n> <!-- -->\n>\n> - b\n", "Q");
    check_example(303, "Foo\n\n- bar\n- baz\n", "PL");
    check_example(304,
        "The number of windows in my house is 14.  The number of doors is 6.\n", "P");
    check_example(305, "The number of windows in my house is\n\n1. The number of doors is 6.\n", "PL");
}

BLITZ_MD_TEST(blocks_blocks_indented_after_a_list_stay_outside_it) {
    check_example(257, "- one\n\n<!-- -->\n\n     two\n", "LC");
    check_example(309, "- foo\n\n  notcode\n\n- foo\n\n<!-- -->\n\n    code\n", "LMC");
    check_example(313, "1. a\n\n2. b\n\n<!-- -->\n\n    3. c\n", "LC");
    check_document("-   a\n\n  <div>\n", "- a\n\n<!-- -->\n\n  <div>\n", "LM");
    check_document("-   a\n\n  [b]: /u\n", "- a\n\n<!-- -->\n\n  [b]: /u\n", "LR");
    check_document("1.   a\n\n    code\n", "1. a\n\n<!-- -->\n\n    code\n", "LC");
    check_document("-    a\n\n\tcode\n", "- a\n\n<!-- -->\n\n    code\n", "LC");
    // The literal's own leading space carries the code up to the item's text.
    check_document("100.    a\n\n     code\n", "100. a\n\n<!-- -->\n\n     code\n", "LC");
}

// Blocks indented less than the last item's text can't join it, so they get
// no separator.
BLITZ_MD_TEST(blocks_blocks_indented_less_than_the_last_item_need_no_separator) {
    check_document("-    a\n\n <div>\n", "- a\n\n <div>\n", "LM");
    check_document("-    a\n\n [b]: /u\n", "- a\n\n [b]: /u\n", "LR");
    check_document("1.   a\n\n  <div>\n", "1. a\n\n  <div>\n", "LM");
    check_document("100. a\n\n    code\n", "100. a\n\n    code\n", "LC");
    check_document("1. a\n100. b\n\n    code\n", "1. a\n2. b\n\n<!-- -->\n\n    code\n", "LC");
    check_document("99. a\n99.  b\n\n    code\n", "99. a\n100. b\n\n    code\n", "LC");
    check_document("99999. a\n\n      code\n", "99999. a\n\n      code\n", "LC");
}

BLITZ_MD_TEST(blocks_ordered_markers_count_up_from_the_start) {
    check_document("9. a\n9. b\n9. c\n", "9. a\n10. b\n11. c\n", "L");
    check_document("9. a\n9. b\n\n       code\n", "9. a\n\n10. b\n\n        code\n", "L");
    check_document("9. a\n9.     code\n", "9. a\n10.     code\n", "L");
    check_document("9. a\n9. b\n\n   c\n", "9. a\n\n10. b\n\n    c\n", "L");
}

// A tenth digit would no longer be a list marker, so counting stops at nine.
BLITZ_MD_TEST(blocks_ordered_markers_stop_counting_at_nine_digits) {
    check_document("999999999. a\n1. b\n", "999999999. a\n999999999. b\n", "L");
    check_document("999999998. a\n1. b\n1. c\n",
                   "999999998. a\n999999999. b\n999999999. c\n", "L");
}

// Three markers on one line, as in "- - -", would read as a thematic break.
BLITZ_MD_TEST(blocks_lines_hold_at_most_two_list_markers) {
    check_document("- + *\n", "- -\n    -\n", "L");
    check_document("- + * -\n", "- -\n    - -\n", "L");
    check_document("- - - a\n", "- -\n    - a\n", "L");
    check_document("1. - 2. a\n", "1. -\n     2. a\n", "L");
    check_document("> - + *\n", "> - -\n>     -\n", "Q");
    check_document("- > - + *\n", "- > - -\n  >     -\n", "L");
}

BLITZ_MD_TEST(blocks_fences_closed_by_their_container) {
    check_example(128, "> ```\n> aaa\n> ```\n\nbbb\n", "QP");
    check_example(237, "> ```\n> ```\n\nfoo\n\n```\n```\n", "QPC");
    check_document("- a\n- ```\n  b\n- c\n", "- a\n- ```\n  b\n  ```\n- c\n", "L");
}

BLITZ_MD_TEST(blocks_reference_links_resolve_definitions_in_containers) {
    const auto first_inline = [](const Block& block) -> const Inline& {
        if (const auto* list = std::get_if<List>(&block)) {
            return std::get<Paragraph>(list->items.front().children.front()).children.front();
        }
        return std::get<Paragraph>(block).children.front();
    };

    Document quoted{"> [foo]: /url\n\n- [foo]\n"};
    match(quoted);
    require(std::holds_alternative<Link>(first_inline(quoted.blocks[1])),
            "expected the list item to link to the definition in the blockquote");

    Document listed{"[bar]\n\n- [bar]: /u\n"};
    match(listed);
    require(std::holds_alternative<Link>(first_inline(listed.blocks[0])),
            "expected the paragraph to link to the later definition in the list item");

    Document example_218{corpus.get_example(218).markdown};
    match(example_218);
    require(std::holds_alternative<Link>(first_inline(example_218.blocks[0])),
            "expected example 218 to link to the definition in the blockquote");

    Document emphasized{"- [*a*]: /u\n\n[*a*]\n"};
    match(emphasized);
    require(std::holds_alternative<Link>(first_inline(emphasized.blocks[1])),
            "expected the emphasized label to link to the definition in the list item");

    check_example(218, "[foo]\n\n> [foo]: /url\n", "PQ");
    check_document("> [foo]: /url\n\n- [foo]\n", "> [foo]: /url\n\n- [foo]\n", "QL");
    check_document("- [*a*]: /u\n\n[*a*]\n", "- [*a*]: /u\n\n[*a*]\n", "LP");
    // Unresolved, the label would be formatted as `[*a*]`.
    check_document("- [_a_]: /u\n\n[_a_]\n", "- [_a_]: /u\n\n[_a_]\n", "LP");
}

BLITZ_MD_TEST(blocks_indented_lines_after_breaks_inside_containers) {
    check_document("> foo\\\n>     # bar\n", "> foo\\\n>     # bar\n", "Q");
    check_document("> foo  \n>     # bar\n", "> foo\\\n>     # bar\n", "Q");
    check_document("> foo\\\n>   bar\n", "> foo\\\n> bar\n", "Q");
    check_document("- foo\\\n      # bar\n", "- foo\\\n      # bar\n", "L");
    check_document("- foo  \n        bar\n", "- foo\\\n        bar\n", "L");
    check_document("> `a\n>     # b`\n", "> `a\n>     # b`\n", "Q");
    check_document("> `a\n    # b`\n", "> `a\n>     # b`\n", "Q");
    check_document("- `a\n      # b`\n", "- `a\n      # b`\n", "L");
    check_document("10. `a\n         # b`\n", "10. `a\n         # b`\n", "L");
}

// Container prefixes can end at other columns than in the source, which would
// change the width of tabs, so indentation inside containers is written as spaces.
BLITZ_MD_TEST(blocks_indentation_tabs_inside_containers_become_spaces) {
    check_document("> a\\\n\t# b\n", "> a\\\n>     # b\n", "Q");
    check_document("-   foo\\\n    \t# bar\n", "- foo\\\n      # bar\n", "L");
    check_document(" - > \t</div>\n", "- >    </div>\n", "L");
    check_document("- a\n\n  b\tc\n", "- a\n\n  b\tc\n", "L");
}

BLITZ_MD_TEST(blocks_table_cells_get_inline_formatting) {
    check_document("| _a_ | __b__ |\n| --- | :-: |\n|  _c_  |d|\n",
                   "| *a* | **b** |\n| --- | :-: |\n|  *c*  |d|\n", "X");
    check_document("_a_ | b\n:--|--:\nc |_d_\n", "*a* | b\n:--|--:\nc |*d*\n", "X");
    check_document("| a |\n| - |\n| [_l_](/u \"t\") `_c_` |\n",
                   "| a |\n| - |\n| [*l*](/u \"t\") `_c_` |\n", "X");
    // Body rows keep the cells they have, fewer or more than the header's.
    check_document("| a | b |\n| - | - |\n| _c_ |\n| d | e | _f_ |\n",
                   "| a | b |\n| - | - |\n| *c* |\n| d | e | *f* |\n", "X");
    check_document("| a | b |\n| - | - |\n||   |\n", "| a | b |\n| - | - |\n||   |\n", "X");
}

BLITZ_MD_TEST(blocks_table_cells_keep_the_source_around_their_content) {
    Document document{"|  a \\| b|c  \n|-|-|\n"};
    match(document);
    const auto& header = std::get<Table>(document.blocks.front()).header;
    require(header.cells.size() == 2, "expected the escaped pipe to stay in the first cell");
    require(header.cells[0].before == "|  " && header.cells[1].before == "|",
            "expected the pipes and spacing before each cell's content");
    require(std::get<Text>(header.cells[0].children.front()).source.starts_with("a "),
            "expected the first cell's content to start after its spacing");
    require(header.after == "  ", "expected the trailing whitespace after the last cell");
    require(std::get<Table>(document.blocks.front()).delimiter == "|-|-|",
            "expected the delimiter row as written");
    check_document("|  a \\| b|c  \n|-|-|\n", "|  a \\| b|c\n|-|-|\n", "X");
}

BLITZ_MD_TEST(blocks_table_cells_with_escaped_pipes_keep_their_boundaries) {
    check_document("| _a_ \\| b | c |\n| --- | --- |\n| `x\\|y` | \\\\| d |\n",
                   "| *a* \\| b | c |\n| --- | --- |\n| `x\\|y` | \\\\| d |\n", "X");
    check_document("a \\|\n-\\|\n", "a \\| -\\|\n", "P");
    // The escaped pipe joins the cells, so the header has one cell, not two.
    check_document("| a \\| b |\n| - | - |\n", "| a \\| b | | - | - |\n", "P");
    check_document("a \\| b | c\n- | -\n", "a \\| b | c\n\n- | -\n", "PL");
}

BLITZ_MD_TEST(blocks_table_rows_lose_trailing_whitespace) {
    check_document("| a | b |  \n| - | - |\t\n| c | d  \n| e |   |\t \n",
                   "| a | b |\n| - | - |\n| c | d\n| e |   |\n", "X");
    check_document("> a | b \n> -|- \n> c \n", "> a | b\n> -|-\n> c\n", "Q");
}

BLITZ_MD_TEST(blocks_tables_end_at_blank_lines_and_other_blocks) {
    check_document("| a |\n| - |\n| b |\n\nc\n", "| a |\n| - |\n| b |\n\nc\n", "XP");
    check_document("| a |\n| - |\n> b\n", "| a |\n| - |\n\n> b\n", "XQ");
    check_document("| a |\n| - |\n# b\n", "| a |\n| - |\n\n# b\n", "XH");
    check_document("| a |\n| - |\n***\n", "| a |\n| - |\n\n***\n", "XT");
    check_document("| a |\n| - |\n- b\n", "| a |\n| - |\n\n- b\n", "XL");
    check_document("| a |\n| - |\n2) b\n", "| a |\n| - |\n\n2. b\n", "XL");
    check_document("| a |\n| - |\n```\nb\n```\n", "| a |\n| - |\n\n```\nb\n```\n", "XC");
    check_document("| a |\n| - |\n    b\n", "| a |\n| - |\n\n    b\n", "XC");
    check_document("| a |\n| - |\n<div>\n", "| a |\n| - |\n\n<div>\n", "XM");
    check_document("| a |\n| - |\n<span>\n", "| a |\n| - |\n\n<span>\n", "XM");
    // A line of a single pipe has no cells, so it is not a row.
    check_document("| a |\n| - |\n|\n", "| a |\n| - |\n\n|\n", "XP");
    // Lines that look like setext underlines or definitions are rows.
    check_document("| a |\n| - |\n===\n[b]: /u\n", "| a |\n| - |\n===\n[b]: /u\n", "X");
}

BLITZ_MD_TEST(blocks_tables_start_where_gfm_starts_them) {
    // The header row is the last line of a paragraph, and earlier lines stay one.
    check_document("text\n| _a_ |\n| - |\n", "text\n\n| *a* |\n| - |\n", "PX");
    check_document("[d]: /u\n| [a][d] |\n| - |\n", "[d]: /u\n\n| [a][d] |\n| - |\n", "RX");
    // Leading whitespace before a row is dropped, as on paragraph lines.
    check_document("text\n      | a |\n   | - |\n  | b |\n", "text\n\n| a |\n| - |\n| b |\n", "PX");
    // Written after a blank line, the header row would otherwise start a list.
    check_document("text\n2) a | b\n-|-\n", "text\n\n2\\) a | b\n-|-\n", "PX");
    check_document("| a | b |\n| - |\n", "| a | b | | - |\n", "P");
    check_document("| a |\n| x |\n", "| a | | x |\n", "P");
    check_document("| a |\n| : |\n", "| a | | : |\n", "P");
    check_document("| a |\n|\n", "| a | |\n", "P");
    check_document("a\n---\n", "## a\n", "H");
}

BLITZ_MD_TEST(blocks_tables_inside_lists_and_blockquotes) {
    check_document("- | _a_ |\n  | --- |\n  | b |\n- c\n", "- | *a* |\n  | --- |\n  | b |\n- c\n",
                   "L");
    check_document("1. text\n   a | _b_\n   --|--\n", "1. text\n   a | *b*\n   --|--\n", "L");
    check_document("> | _a_ |  \n> |---|\n> b\n>\n> c\n", "> | *a* |\n> |---|\n> b\n>\n> c\n",
                   "Q");
    check_document("- > a|_b_\n  > -|-\n", "- > a|*b*\n  > -|-\n", "L");
    // Rows are never lazy continuation lines, so these lines end the table.
    check_document("> | a |\n> | - |\nb\n", "> | a |\n> | - |\n\nb\n", "QP");
    check_document("- | a |\n  | - |\nb\n", "- | a |\n  | - |\n\nb\n", "LP");
    // A blank line between the table and the next block makes the list loose.
    check_document("- | a |\n  | - |\n\n  b\n- c\n", "- | a |\n  | - |\n\n  b\n\n- c\n", "L");
}

BLITZ_MD_TEST(blocks_escapes_and_entities_stay_literal_in_code_and_definitions) {
    check_unchanged_examples({18, 36, 110}, "C");
    check_unchanged_examples({19, 24, 34}, "C");
    check_unchanged_examples({23, 33}, "PR");
    check_unchanged_examples({31}, "M");
    check_example(38, "&#42; foo\n\n- foo\n", "PL");
}

BLITZ_MD_TEST(blocks_thematic_breaks_end_or_fill_list_items) {
    check_example(57, "- foo\n\n***\n\n- bar\n", "LTL");
    check_example(60, "- Foo\n\n***\n\n- Bar\n", "LTL");
    check_example(61, "- Foo\n- ***\n", "L");
}

BLITZ_MD_TEST(blocks_setext_underlines_do_not_continue_containers) {
    check_example(92, "> Foo\n\n***\n", "QT");
    check_example(93, "> foo bar ===\n", "Q");
    check_example(94, "- Foo\n\n***\n", "LT");
    check_example(99, "- foo\n\n***\n", "LT");
    check_example(101, "> foo\n\n***\n", "QT");
}

BLITZ_MD_TEST(blocks_list_content_is_not_indented_code) {
    check_example(108, "- foo\n\n  bar\n", "L");
    check_example(109, "1. foo\n\n   - bar\n", "L");
}

BLITZ_MD_TEST(blocks_html_blocks_end_with_their_container) {
    check_unchanged_examples({174}, "QP");
    check_unchanged_examples({175}, "L");
}

BLITZ_MD_TEST(blocks_definitions_between_blocks_without_blank_lines) {
    check_example(214, "# [Foo]\n\n[foo]: /url\n\n> bar\n", "HRQ");
}

BLITZ_MD_TEST(blocks_paragraphs_of_inline_examples) {
    check_unchanged_examples({354}, "PPP");
    check_unchanged_examples({626}, "PP");
}

BLITZ_MD_TEST(blocks_backslash_and_spaces_at_the_end_of_a_heading) {
    check_example(646, "### foo\\\n", "H");
    check_example(647, "### foo\n", "H");
}

BLITZ_MD_TEST(blocks_link_titles_spanning_lines_inside_containers) {
    check_document("> [a](/u\n> \"t\n>   u\") b\n", "> [a](/u\n> \"t\n>   u\") b\n", "Q");
    check_document("> [a](/u\n\"t\n  u\") b\n", "> [a](/u\n> \"t\n>   u\") b\n", "Q");
    check_document("- [a](/u\n  \"t\n    u\") b\n", "- [a](/u\n  \"t\n    u\") b\n", "L");
    check_document("1.  [a](/u\n    \"t\n      u\")\n", "1. [a](/u\n   \"t\n     u\")\n", "L");
}

BLITZ_MD_TEST(blocks_inline_html_spanning_lines_inside_containers) {
    check_document("- x <span\n    class=\"y\"> z\n", "- x <span\n    class=\"y\"> z\n", "L");
    check_document("1.  x <span\n      class=\"y\"> z\n", "1. x <span\n     class=\"y\"> z\n", "L");
    check_document("> x <span\n>   class=\"y\"> z\n", "> x <span\n>   class=\"y\"> z\n", "Q");
    check_document("> x <span\nclass=\"y\"> z\n", "> x <span\n> class=\"y\"> z\n", "Q");
}

// Returns the first paragraph, descending through the first child of each
// blockquote and the first item of each list.
const Paragraph& first_paragraph(const Block& block) {
    if (const auto* quote = std::get_if<Blockquote>(&block)) {
        return first_paragraph(quote->children.front());
    }
    if (const auto* list = std::get_if<List>(&block)) {
        return first_paragraph(list->items.front().children.front());
    }
    return std::get<Paragraph>(block);
}

void require_hard_break_inside_emphasis(std::string_view source) {
    Document document{std::string(source)};
    match(document);
    const auto& paragraph = first_paragraph(document.blocks.front());
    const auto* emphasis =
        paragraph.children.size() == 1 ? std::get_if<Emphasis>(&paragraph.children.front()) : nullptr;
    require(emphasis && emphasis->children.size() == 3 &&
            std::holds_alternative<HardBreak>(emphasis->children[1]),
            "expected the hard break inside the emphasis for: " + std::string(source));
}

BLITZ_MD_TEST(blocks_hard_breaks_inside_emphasis_inside_containers) {
    check_document("> *foo  \n> bar*\n", "> *foo\\\n> bar*\n", "Q");
    check_document("> **foo\\\n> bar**\n", "> **foo\\\n> bar**\n", "Q");
    check_document("- *foo  \n  bar*\n", "- *foo\\\n  bar*\n", "L");
    check_document("1. _foo\\\n   bar_\n", "1. *foo\\\n   bar*\n", "L");

    for (const std::string_view source :
         {"> *foo  \n> bar*\n", "- *foo  \n  bar*\n", "1. _foo\\\n   bar_\n"}) {
        require_hard_break_inside_emphasis(source);
    }
}

BLITZ_MD_TEST(blocks_hard_breaks_in_lists_and_blockquotes_nested_in_each_other) {
    check_document("- > foo  \n  > bar\n", "- > foo\\\n  > bar\n", "L");
    check_document("- > foo\\\n  > bar\n", "- > foo\\\n  > bar\n", "L");
    check_document("> - foo  \n>   bar\n", "> - foo\\\n>   bar\n", "Q");
    check_document("> 1. foo\\\n>    bar\n", "> 1. foo\\\n>    bar\n", "Q");
}

BLITZ_MD_TEST(blocks_crlf_line_endings_inside_containers_and_tables) {
    check_document("> a\r\n> b  \r\n> c\r\n", "> a b\\\n> c\n", "Q");
    check_document("> a\r\n>\r\n> b\r\n", "> a\n>\n> b\n", "Q");
    check_document("- a\r\n  b  \r\n  c\r\n- d\r\n", "- a b\\\n  c\n- d\n", "L");
    check_document("1. a\r\n\r\n   b\r\n", "1. a\n\n   b\n", "L");
    check_document("| a | b |\r\n| - | - |\r\n| _c_ | d |\r\n",
                   "| a | b |\n| - | - |\n| *c* | d |\n", "X");
    check_document("> | a |\r\n> | - |\r\n> | b |\r\n", "> | a |\n> | - |\n> | b |\n", "Q");
    check_document("- | a |\r\n  | - |\r\n", "- | a |\n  | - |\n", "L");
}

BLITZ_MD_TEST(blocks_code_with_blank_lines_inside_blockquotes) {
    check_document("> ```\n> a\n>\n> b\n> ```\n", "> ```\n> a\n>\n> b\n> ```\n", "Q");
    check_document("> ~~~\n> a\n>\n>\n> b\n> ~~~\n", "> ~~~\n> a\n>\n>\n> b\n> ~~~\n", "Q");
    check_document(">     a\n>\n>     b\n", ">     a\n>\n>     b\n", "Q");
    check_document(">     a\n>\n>\n>     b\n", ">     a\n>\n>\n>     b\n", "Q");
}

BLITZ_MD_TEST(blocks_ordered_markers_widen_inside_blockquotes) {
    check_document("> 9. a\n> 9. b\n>\n>    c\n", "> 9. a\n>\n> 10. b\n>\n>     c\n", "Q");
    check_document("> 9. a\n> 9. b\n", "> 9. a\n> 10. b\n", "Q");
}

BLITZ_MD_TEST(blocks_adjacent_lists_with_two_paragraph_items_stay_separate) {
    check_document("- a\n\n  b\n+ c\n\n  d\n", "- a\n\n  b\n\n<!-- -->\n\n- c\n\n  d\n", "LL");
    check_document("1. a\n\n   b\n1) c\n\n   d\n", "1. a\n\n   b\n\n<!-- -->\n\n1. c\n\n   d\n", "LL");
}

BLITZ_MD_TEST(blocks_table_cells_escape_and_merge_emphasis) {
    check_document("| _a*_ | *c*_d_ |\n| - | - |\n", "| *a\\** | *cd* |\n| - | - |\n", "X");
    check_document("| a | b |\n| - | - |\n| _a*_ | *c*_d_ |\n",
                   "| a | b |\n| - | - |\n| *a\\** | *cd* |\n", "X");
}
