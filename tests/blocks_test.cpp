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

// Example 42 is the only example of the Precedence section, and it is a list.
// Until lists are matched (#13), this pins its current paragraph form;
// #13 replaces the expectation.
BLITZ_MD_TEST(blocks_precedence_example_without_lists) {
    check_unchanged_examples({42}, "P");
}
