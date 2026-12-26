#include "document_equivalence.hpp"
#include "test_runner.hpp"

#include <array>

namespace {

using namespace blitz_md;
using blitz_md::test::require;

std::optional<std::string> difference(std::span<const Block> input, std::span<const Block> output) {
    Document before("");
    Document after("");
    before.blocks = input;
    after.blocks = output;
    return document_difference(before, after);
}

void equal(Block input, Block output) {
    const auto mismatch = difference(std::span(&input, 1), std::span(&output, 1));
    require(!mismatch, mismatch.value_or(""));
}

void unequal(Block input, Block output, std::string_view path) {
    const auto mismatch = difference(std::span(&input, 1), std::span(&output, 1));
    require(mismatch == path, mismatch.value_or("expected a difference"));
}

} // namespace

BLITZ_MD_TEST(document_equivalence_normalizes_break_whitespace) {
    const std::array<Inline, 3> soft{Text{"first \t"}, SoftBreak{}, Text{"\t second"}};
    const std::array<Inline, 1> space{Text{"first second"}};
    equal(Paragraph{soft}, Paragraph{space});

    const std::array<Inline, 1> trailing{Text{"first second \t"}};
    equal(Paragraph{trailing}, Paragraph{space});
    equal(Heading{2, trailing}, Heading{2, space});
    unequal(Heading{2, space}, Heading{3, space}, "document.blocks[0].level");

    const std::array<Inline, 3> hard{Text{"first"}, HardBreak{}, Text{" \tsecond"}};
    const std::array<Inline, 3> hard_clean{Text{"first"}, HardBreak{}, Text{"second"}};
    equal(Paragraph{hard}, Paragraph{hard_clean});
    unequal(Paragraph{hard}, Paragraph{soft}, "document.blocks[0].inlines[1]");
}

BLITZ_MD_TEST(document_equivalence_compares_heading_line_breaks_as_spaces) {
    const std::array<Inline, 3> hard{Text{"first"}, HardBreak{}, Text{" \tsecond"}};
    const std::array<Inline, 1> space{Text{"first second"}};
    equal(Heading{1, hard}, Heading{1, space});
    unequal(Paragraph{hard}, Paragraph{space}, "document.blocks[0].inlines[1]");

    const std::array<Inline, 3> escaped{Text{"first\\"}, HardBreak{true}, Text{"second"}};
    const std::array<Inline, 1> escaped_space{Text{"first\\ second"}};
    equal(Heading{1, escaped}, Heading{1, escaped_space});

    const std::array<std::string_view, 2> code_lines{"a\r\n", "  b"};
    const std::array<std::string_view, 1> code_line{"a   b"};
    const std::array<Inline, 1> code{CodeSpan{code_lines, 1}};
    const std::array<Inline, 1> code_joined{CodeSpan{code_line, 1}};
    equal(Heading{1, code}, Heading{1, code_joined});
    unequal(Paragraph{code}, Paragraph{code_joined}, "document.blocks[0].inlines[0].literal.lines[0]");

    const std::array<std::string_view, 1> code_other{"a  b"};
    const std::array<Inline, 1> code_different{CodeSpan{code_other, 1}};
    unequal(Heading{1, code}, Heading{1, code_different}, "document.blocks[0].inlines[0].literal");

    const std::array<Inline, 1> label{Text{"link"}};
    const std::array<std::string_view, 2> target_lines{"(/url\r\n", "  \"title\")"};
    const std::array<std::string_view, 1> target_line{"(/url   \"title\")"};
    const std::array<std::string_view, 1> target_other{"(/url  \"title\")"};
    const std::array<Inline, 1> link{Link{label, target_lines}};
    const std::array<Inline, 1> link_joined{Link{label, target_line}};
    const std::array<Inline, 1> link_different{Link{label, target_other}};
    equal(Heading{1, link}, Heading{1, link_joined});
    unequal(Heading{1, link}, Heading{1, link_different}, "document.blocks[0].inlines[0].target");
    unequal(Paragraph{link}, Paragraph{link_joined}, "document.blocks[0].inlines[0].target.lines[0]");

    const std::array<std::string_view, 2> html_lines{"<span\n", " class=\"x\">"};
    const std::array<std::string_view, 1> html_line{"<span  class=\"x\">"};
    const std::array<std::string_view, 1> html_other{"<span class=\"x\">"};
    const std::array<Inline, 1> html{VerbatimInline{html_lines}};
    const std::array<Inline, 1> html_joined{VerbatimInline{html_line}};
    const std::array<Inline, 1> html_different{VerbatimInline{html_other}};
    equal(Heading{1, html}, Heading{1, html_joined});
    unequal(Heading{1, html}, Heading{1, html_different}, "document.blocks[0].inlines[0]");
    unequal(Paragraph{html}, Paragraph{html_joined}, "document.blocks[0].inlines[0].lines[0]");
}

BLITZ_MD_TEST(document_equivalence_flattens_only_matching_emphasis) {
    const std::array<Inline, 1> text{Text{"words"}};
    const std::array<Inline, 1> emphasis{Emphasis{text}};
    const std::array<Inline, 1> nested_emphasis{Emphasis{emphasis}};
    equal(Paragraph{nested_emphasis}, Paragraph{emphasis});

    const std::array<Inline, 1> strong{StrongEmphasis{text}};
    const std::array<Inline, 1> nested_strong{StrongEmphasis{strong}};
    equal(Paragraph{nested_strong}, Paragraph{strong});

    const std::array<Inline, 1> mixed{StrongEmphasis{emphasis}};
    unequal(Paragraph{mixed}, Paragraph{strong}, "document.blocks[0].inlines[0]");
}

BLITZ_MD_TEST(document_equivalence_merges_adjacent_emphasis_and_compares_mixed_wrappers) {
    const std::array<Inline, 1> first{Text{"a"}}, second{Text{"b"}}, joined{Text{"ab"}};
    const std::array<Inline, 2> adjacent_emphasis{Emphasis{first}, Emphasis{second}};
    const std::array<Inline, 2> adjacent_strong{StrongEmphasis{first}, StrongEmphasis{second}};
    const std::array<Inline, 1> emphasis{Emphasis{joined}}, strong{StrongEmphasis{joined}};
    equal(Paragraph{adjacent_emphasis}, Paragraph{emphasis});
    equal(Paragraph{strong}, Paragraph{adjacent_strong});

    const std::array<Inline, 1> strong_outside{StrongEmphasis{adjacent_emphasis}};
    const std::array<Inline, 1> emphasis_outside{Emphasis{strong}};
    equal(Paragraph{strong_outside}, Paragraph{emphasis_outside});
    equal(Paragraph{emphasis_outside}, Paragraph{strong_outside});

    const std::array<Inline, 2> partial_children{StrongEmphasis{first}, Text{"b"}};
    const std::array<Inline, 1> partial{Emphasis{partial_children}};
    unequal(Paragraph{strong_outside}, Paragraph{partial}, "document.blocks[0].inlines[0]");

    const std::array<Inline, 1> other{Text{"ac"}};
    const std::array<Inline, 1> other_strong{StrongEmphasis{other}};
    const std::array<Inline, 1> other_emphasis_outside{Emphasis{other_strong}};
    unequal(Paragraph{strong_outside}, Paragraph{other_emphasis_outside},
            "document.blocks[0].inlines[0].inlines[1].inlines[0]");
}

BLITZ_MD_TEST(document_equivalence_merges_only_the_style_shared_at_a_boundary) {
    const std::array<Inline, 1> first{Text{"a"}}, second{Text{"b"}};
    const std::array<Inline, 1> first_emphasis{Emphasis{first}};
    const std::array<Inline, 2> siblings{StrongEmphasis{first_emphasis}, Emphasis{second}};
    const std::array<Inline, 2> strong_then_text{StrongEmphasis{first}, Text{"b"}};
    const std::array<Inline, 1> shared_emphasis{Emphasis{strong_then_text}};
    equal(Paragraph{siblings}, Paragraph{shared_emphasis});
    equal(Paragraph{shared_emphasis}, Paragraph{siblings});

    const std::array<Inline, 2> adjacent_emphasis{Emphasis{first}, Emphasis{second}};
    const std::array<Inline, 1> strong_outside{StrongEmphasis{adjacent_emphasis}};
    unequal(Paragraph{siblings}, Paragraph{strong_outside}, "document.blocks[0].inlines[0]");
}

BLITZ_MD_TEST(document_equivalence_normalizes_only_formatter_escapes) {
    const std::array<Inline, 1> star{Text{"a*b"}};
    const std::array<Inline, 1> escaped_star{Text{"a\\*b"}};
    equal(Paragraph{star}, Paragraph{escaped_star});

    const std::array<Inline, 1> escaped_backslash{Text{R"(a\\*b)"}};
    const std::array<Inline, 1> escaped_backslash_and_star{Text{R"(a\\\*b)"}};
    unequal(Paragraph{escaped_backslash}, Paragraph{escaped_star}, "document.blocks[0].inlines[0]");
    equal(Paragraph{escaped_backslash}, Paragraph{escaped_backslash_and_star});

    for (const std::string_view escaped : {"1\\.", "1\\)", "\\+", "\\-", "\\_", "\\=", "\\#"}) {
        std::string plain(escaped);
        plain.erase(plain.find('\\'), 1);
        const std::array<Inline, 1> original{Text{plain}};
        const std::array<Inline, 1> added{Text{escaped}};
        equal(Paragraph{original}, Paragraph{added});
    }

    const std::array<Inline, 1> less_than{Text{"a < b"}};
    const std::array<Inline, 1> escaped_less_than{Text{"a \\< b"}};
    unequal(Paragraph{less_than}, Paragraph{escaped_less_than}, "document.blocks[0].inlines[0]");

    const std::array<std::string_view, 1> tag{"<span>"};
    const std::array<Inline, 1> html{VerbatimInline{tag}};
    const std::array<Inline, 1> escaped_html{Text{"\\<span>"}};
    unequal(Paragraph{html}, Paragraph{escaped_html}, "document.blocks[0].inlines[0]");
}

BLITZ_MD_TEST(document_equivalence_normalizes_line_endings_and_preserves_code_span_indent) {
    const std::array<std::string_view, 3> mixed{"one\r\n", " two\r", " three"};
    const std::array<std::string_view, 3> lf{"one\n", " two\n", " three"};
    const std::array<std::string_view, 3> unindented{"one\n", "two\n", " three"};
    const std::array<Inline, 1> original{CodeSpan{mixed}};
    const std::array<Inline, 1> normalized{CodeSpan{lf}};
    const std::array<Inline, 1> changed{CodeSpan{unindented}};
    equal(Paragraph{original}, Paragraph{normalized});
    equal(HtmlBlock{mixed}, HtmlBlock{lf});
    unequal(Paragraph{original}, Paragraph{changed}, "document.blocks[0].inlines[0].literal.lines[1]");
}

BLITZ_MD_TEST(document_equivalence_ignores_table_row_end_whitespace) {
    const std::array<Inline, 1> content{Text{"cell"}};
    const std::array<TableCell, 1> cells{TableCell{"| ", content}};
    const std::array<TableRow, 1> original{TableRow{cells, " | \t"}};
    const std::array<TableRow, 1> normalized{TableRow{cells, " |"}};
    equal(Table{original[0], "| --- | \t", original},
          Table{normalized[0], "| --- |", normalized});

    const std::array<Inline, 1> trailing{Text{"cell \t"}};
    const std::array<TableCell, 1> trailing_cells{TableCell{"| ", trailing}};
    equal(Table{{trailing_cells, ""}, "| --- |", {}},
          Table{{cells, ""}, "| --- |", {}});
    unequal(Table{{trailing_cells, "|"}, "| --- |", {}},
            Table{{cells, "|"}, "| --- |", {}}, "document.blocks[0].header.cells[0].inlines[0]");
}

BLITZ_MD_TEST(document_equivalence_accepts_closing_an_eof_fence) {
    const std::array<std::string_view, 1> literal{"code\n"};
    const CodeBlock open{literal, CodeFence{"```", "cpp", ""}};
    const CodeBlock closed{literal, CodeFence{"```", "cpp", "```"}};
    equal(open, closed);

    const std::array<std::string_view, 1> unterminated_literal{"code"};
    const CodeBlock unterminated{unterminated_literal, open.fence};
    equal(unterminated, closed);
    equal(closed, unterminated);
    unequal(unterminated, open, "document.blocks[0].literal.lines[0]");

    const std::array<std::string_view, 2> multiline_open{"first\n", "second"};
    const std::array<std::string_view, 2> multiline_closed{"first\n", "second\n"};
    const std::array<std::string_view, 2> missing_earlier_ending{"first", "second"};
    equal(CodeBlock{multiline_open, open.fence}, CodeBlock{multiline_closed, closed.fence});
    unequal(CodeBlock{missing_earlier_ending, open.fence}, CodeBlock{multiline_closed, closed.fence},
            "document.blocks[0].literal.lines[0]");

    const std::array<std::string_view, 1> extra_ending{"code\n\n"};
    unequal(unterminated, CodeBlock{extra_ending, closed.fence}, "document.blocks[0].literal.lines[0]");
    unequal(open, CodeBlock{literal, CodeFence{"```", "cpp", "````"}},
            "document.blocks[0].fence.closing");

    const std::array<Block, 2> input{open, ThematicBreak{}};
    const std::array<Block, 2> output{closed, ThematicBreak{}};
    require(difference(input, output) == "document.blocks[0].fence.closing",
            "an open fence can only be closed at the end of its container");

    const std::array<Block, 1> open_alone{open};
    const std::array<Block, 1> closed_alone{closed};
    equal(Blockquote{open_alone}, Blockquote{closed_alone});
    const std::array<ListItem, 2> open_items{ListItem{open_alone}, ListItem{input}};
    const std::array<ListItem, 2> closed_items{ListItem{closed_alone}, ListItem{input}};
    equal(List{std::nullopt, true, open_items}, List{std::nullopt, true, closed_items});
    unequal(Blockquote{input}, Blockquote{output}, "document.blocks[0].blocks[0].fence.closing");
}

BLITZ_MD_TEST(document_equivalence_ignores_only_inserted_separators_between_same_kind_lists) {
    const std::array<ListItem, 1> items{ListItem{}};
    const List unordered{std::nullopt, true, items};
    const List ordered{1, true, items};
    const std::array<std::string_view, 1> comment{"<!-- -->\n"};
    const HtmlBlock separator{comment};
    const std::array<Block, 2> input{unordered, unordered};
    const std::array<Block, 3> output{unordered, separator, unordered};
    require(!difference(input, output), "expected the inserted separator to be ignored");
    require(difference(output, input) == "document.blocks[1]",
            "a source separator must be preserved");
    equal(Blockquote{input}, Blockquote{output});
    const std::array<Block, 2> ordered_input{ordered, ordered};
    const std::array<Block, 3> ordered_output{ordered, separator, ordered};
    require(!difference(ordered_input, ordered_output),
            "expected the inserted separator between ordered lists to be ignored");

    const std::array<std::string_view, 1> other_comment{"<!-- keep -->"};
    const std::array<Block, 3> other_output{unordered, HtmlBlock{other_comment}, unordered};
    require(difference(input, other_output) == "document.blocks[1]",
            "other comments are meaningful");

    const std::array<Block, 2> mixed_input{unordered, ordered};
    const std::array<Block, 3> mixed_output{unordered, separator, ordered};
    require(difference(mixed_input, mixed_output) == "document.blocks[1]",
            "a separator between unlike lists is meaningful");
    unequal(unordered, List{std::nullopt, false, items}, "document.blocks[0].tight");
}

BLITZ_MD_TEST(document_equivalence_ignores_separators_before_indented_blocks_after_lists) {
    const std::array<ListItem, 1> items{ListItem{}};
    const List list{std::nullopt, true, items};
    const std::array<std::string_view, 1> comment{"<!-- -->\n"};
    const HtmlBlock separator{comment};
    const std::array<std::string_view, 1> literal{"code"};
    const std::array<std::string_view, 1> indented_html{"  <div>"};
    const std::array<std::string_view, 1> indented_definition{"\t[a]: /u"};
    const std::array<std::string_view, 1> html{"<div>"};

    for (const Block& next : {Block{CodeBlock{literal, std::nullopt}},
                              Block{HtmlBlock{indented_html}},
                              Block{LinkReferenceDefinition{indented_definition}}}) {
        const std::array<Block, 2> input{list, next};
        const std::array<Block, 3> output{list, separator, next};
        require(!difference(input, output), "expected the inserted separator to be ignored");
    }
    for (const Block& next : {Block{CodeBlock{literal, CodeFence{"```", "", "```"}}},
                              Block{HtmlBlock{html}}}) {
        const std::array<Block, 2> input{list, next};
        const std::array<Block, 3> output{list, separator, next};
        require(difference(input, output).value_or("").starts_with("document.blocks[1]"),
                "a separator before an unindented block is meaningful");
    }
}

BLITZ_MD_TEST(document_equivalence_detects_changed_link_and_image_targets) {
    const std::array<Inline, 1> label{Text{"same label"}};
    const std::array<std::string_view, 1> original{"(original.png)"};
    const std::array<std::string_view, 1> changed{"(changed.png)"};
    const std::array<Inline, 1> input_link{Link{label, original}};
    const std::array<Inline, 1> output_link{Link{label, changed}};
    const std::array<Inline, 1> input_image{Image{label, original}};
    const std::array<Inline, 1> output_image{Image{label, changed}};

    unequal(Paragraph{input_link}, Paragraph{output_link}, "document.blocks[0].inlines[0].target.lines[0]");
    unequal(Paragraph{input_image}, Paragraph{output_image}, "document.blocks[0].inlines[0].target.lines[0]");
}

BLITZ_MD_TEST(document_equivalence_reports_the_first_nested_difference) {
    const std::array<Inline, 2> input_text{Text{"same "}, Text{"input"}};
    const std::array<Inline, 2> output_text{Text{"same "}, Text{"output"}};
    const std::array<Block, 2> input{Paragraph{input_text}, Heading{1, {}}};
    const std::array<Block, 2> output{Paragraph{output_text}, Heading{2, {}}};
    unequal(Blockquote{input}, Blockquote{output},
            "document.blocks[0].blocks[0].inlines[1]");
}
