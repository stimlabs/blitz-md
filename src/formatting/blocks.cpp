#include "formatting/blocks.hpp"
#include "formatting/inline.hpp"
#include "matching/blocks.hpp"

#include <algorithm>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <type_traits>

namespace blitz_md {
namespace {

// Separates a list from a following block that would otherwise continue it,
// because the formatter writes one marker per kind and its own indentation.
constexpr std::string_view list_separator = "<!-- -->\n";

// CommonMark accepts at most nine digits in an ordered list marker.
constexpr std::size_t max_list_number = 999999999;

// Three markers on one line, as in "- - -", could read as a thematic break.
constexpr std::size_t max_markers_per_line = 2;

void write_lines(std::span<const std::string_view> lines, std::string_view indent,
                 ByteOutput& output) {
    for (const auto line : lines) {
        const auto content = line.substr(0, line.find_first_of("\r\n"));
        if (!content.empty()) {
            output.write(indent);
            output.write(content);
        }
        output.write("\n");
    }
}

void format_heading(const Heading& heading, ByteOutput& output,
                    const LinkReferenceLabels& references) {
    constexpr std::string_view hashes = "######";
    output.write(hashes.substr(0, heading.level));
    if (!heading.children.empty()) {
        output.write(" ");
        format_inline_on_one_line(heading.children, output, references);
    }
    output.write("\n");
}

void format_code(const CodeBlock& code, ByteOutput& output) {
    if (!code.fence) {
        write_lines(code.literal, "    ", output);
        return;
    }
    const auto& fence = *code.fence;
    output.write(fence.opening);
    write_lines(std::span(&fence.info, 1), {}, output);
    write_lines(code.literal, {}, output);
    output.write(fence.closing.empty() ? fence.opening : fence.closing);
    output.write("\n");
}

std::string_view trim_end(std::string_view source) {
    return source.substr(0, source.find_last_not_of(" \t") + 1);
}

// Copies the table syntax and spacing as written, except trailing whitespace.
void format_row(const TableRow& row, ByteOutput& output, const LinkReferenceLabels& references) {
    for (const auto& cell : row.cells) {
        output.write(cell.before);
        format_inline_in_cell(cell.children, output, references,
                              &cell == &row.cells.front() && cell.before.empty());
    }
    output.write(trim_end(row.after));
    output.write("\n");
}

void format_table(const Table& table, ByteOutput& output, const LinkReferenceLabels& references) {
    format_row(table.header, output, references);
    output.write(trim_end(table.delimiter));
    output.write("\n");
    for (const auto& row : table.rows) {
        if (output.stopped()) {
            return;
        }
        format_row(row, output, references);
    }
}

std::string list_marker(const List& list, std::size_t index) {
    if (!list.start) {
        return "-";
    }
    return std::to_string(std::min(*list.start + index, max_list_number)) + ".";
}

// The column where the text of a list's last item starts, after numbering.
std::size_t last_item_content_column(const List& list) {
    return list_marker(list, list.items.size() - 1).size() + 1;
}

// Counts each tab as a full tab stop, the most it can span, because the
// formatter's prefixes can end at other columns than tab stops.
std::size_t indentation_columns(std::span<const std::string_view> lines) {
    if (lines.empty()) {
        return 0;
    }
    const auto line = lines.front();
    std::size_t columns = 0;
    for (const char character : line.substr(0, line.find_first_not_of(" \t"))) {
        columns += character == '\t' ? 4 : 1;
    }
    return columns;
}

// The columns of indentation a block's first line is written with: the code
// indentation plus the literal's own, or the indentation of copied lines.
std::size_t written_indentation(const Block& block) {
    if (const auto* code = std::get_if<CodeBlock>(&block)) {
        return code->fence ? 0 : 4 + indentation_columns(code->literal);
    }
    if (const auto* html = std::get_if<HtmlBlock>(&block)) {
        return indentation_columns(html->lines);
    }
    const auto* definition = std::get_if<LinkReferenceDefinition>(&block);
    return definition ? indentation_columns(definition->lines) : 0;
}

// HTML blocks and link reference definitions keep their indentation as written.
bool copied_with_indentation(const Block& block) {
    return !std::holds_alternative<CodeBlock>(block) && written_indentation(block) > 0;
}

// The next block would become part of the list: a list of the same kind, or a
// block, such as indented code, written indented up to the last item's text.
bool needs_list_separator(const Block& block, const Block& next) {
    const auto* list = std::get_if<List>(&block);
    if (!list) {
        return false;
    }
    if (const auto* next_list = std::get_if<List>(&next)) {
        return list->start.has_value() == next_list->start.has_value();
    }
    return !list->items.empty() && written_indentation(next) >= last_item_content_column(*list);
}

class BlockFormatter {
public:
    BlockFormatter(ByteOutput& output, const LinkReferenceLabels& references)
        : output_(output), references_(references) {}

    // A tight list item has no blank lines between its blocks. The first block
    // shares its line with markers_on_line list markers of its containers.
    void format_blocks(std::span<const Block> blocks, bool tight,
                       std::size_t markers_on_line = 0) {
        for (std::size_t index = 0; index < blocks.size(); ++index) {
            if (output_.stopped()) {
                return;
            }
            if (index > 0) {
                if (needs_list_separator(blocks[index - 1], blocks[index])) {
                    if (!tight) {
                        output_.write("\n");
                    }
                    output_.write(list_separator);
                }
                if (!tight) {
                    output_.write("\n");
                }
            }
            format_block(blocks[index], index == 0 ? markers_on_line : 0);
        }
    }

private:
    void format_container(std::string first, std::string rest, std::span<const Block> children,
                          bool tight, std::size_t markers_on_line = 0) {
        output_.push_prefix(std::move(first), std::move(rest));
        if (children.empty()) {
            output_.write("\n");
        } else {
            format_blocks(children, tight, markers_on_line);
        }
        output_.pop_prefix();
    }

    // Each item's continuation lines align with the text after its own marker.
    void format_list(const List& list, std::size_t markers_on_line) {
        for (std::size_t index = 0; index < list.items.size(); ++index) {
            if (output_.stopped()) {
                return;
            }
            if (index > 0) {
                if (!list.tight) {
                    output_.write("\n");
                }
                markers_on_line = 0;
            } else if (markers_on_line == max_markers_per_line) {
                // Ends the line of the containers' markers before this marker.
                output_.write("\n");
                markers_on_line = 0;
            }
            const auto marker = list_marker(list, index);
            const auto& children = list.items[index].children;
            const std::string indent(marker.size() + 1, ' ');
            // Spaces after a marker would become part of the marker, so an item
            // that starts with indentation starts on the line after its marker.
            if (!children.empty() && copied_with_indentation(children.front())) {
                output_.write(marker + "\n");
                format_container(indent, indent, children, list.tight);
            } else {
                format_container(marker + " ", indent, children, list.tight, markers_on_line + 1);
            }
        }
    }

    void format_block(const Block& block, std::size_t markers_on_line) {
        std::visit([&](const auto& node) {
            using T = std::decay_t<decltype(node)>;
            if constexpr (std::is_same_v<T, Paragraph>) {
                format_inline(node.children, output_, references_);
                output_.write("\n");
            } else if constexpr (std::is_same_v<T, Heading>) {
                format_heading(node, output_, references_);
            } else if constexpr (std::is_same_v<T, ThematicBreak>) {
                output_.write("***\n");
            } else if constexpr (std::is_same_v<T, CodeBlock>) {
                format_code(node, output_);
            } else if constexpr (std::is_same_v<T, Blockquote>) {
                format_container("> ", "> ", node.children, false);
            } else if constexpr (std::is_same_v<T, List>) {
                format_list(node, markers_on_line);
            } else if constexpr (std::is_same_v<T, Table>) {
                format_table(node, output_, references_);
            } else if constexpr (std::is_same_v<T, HtmlBlock> ||
                                 std::is_same_v<T, LinkReferenceDefinition> ||
                                 std::is_same_v<T, FrontMatter>) {
                write_lines(node.lines, {}, output_);
            } else {
                throw std::logic_error("unsupported block node");
            }
        }, block);
    }

    ByteOutput& output_;
    const LinkReferenceLabels& references_;
};

} // namespace

void format_document(const Document& document, ByteOutput& output) {
    const auto references = link_reference_labels(document.blocks);
    BlockFormatter(output, references).format_blocks(document.blocks, false);
}

} // namespace blitz_md
