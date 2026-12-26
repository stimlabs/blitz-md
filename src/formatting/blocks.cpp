#include "formatting/blocks.hpp"
#include "formatting/inline.hpp"
#include "matching/blocks.hpp"

#include <stdexcept>
#include <string>
#include <type_traits>

namespace blitz_md {
namespace {

// Separates a list from a following block that would otherwise continue it,
// because the formatter writes one marker per kind and its own indentation.
constexpr std::string_view list_separator = "<!-- -->\n";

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
        format_inline(heading.children, output, references);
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

bool starts_with_whitespace(std::span<const std::string_view> lines) {
    return !lines.empty() && (lines.front().starts_with(' ') || lines.front().starts_with('\t'));
}

// HTML blocks and link reference definitions keep their indentation as written.
bool copied_with_indentation(const Block& block) {
    if (const auto* html = std::get_if<HtmlBlock>(&block)) {
        return starts_with_whitespace(html->lines);
    }
    const auto* definition = std::get_if<LinkReferenceDefinition>(&block);
    return definition && starts_with_whitespace(definition->lines);
}

// The next block would become part of the list: a list of the same kind, or a
// block whose first line starts with whitespace, such as indented code.
bool needs_list_separator(const Block& block, const Block& next) {
    const auto* list = std::get_if<List>(&block);
    if (!list) {
        return false;
    }
    if (const auto* next_list = std::get_if<List>(&next)) {
        return list->start.has_value() == next_list->start.has_value();
    }
    if (const auto* code = std::get_if<CodeBlock>(&next)) {
        return !code->fence;
    }
    return copied_with_indentation(next);
}

class BlockFormatter {
public:
    BlockFormatter(ByteOutput& output, const LinkReferenceLabels& references)
        : output_(output), references_(references) {}

    // A tight list item has no blank lines between its blocks.
    void format_blocks(std::span<const Block> blocks, bool tight) {
        for (std::size_t index = 0; index < blocks.size(); ++index) {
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
            format_block(blocks[index]);
        }
    }

private:
    void format_container(std::string first, std::string rest, std::span<const Block> children,
                          bool tight) {
        output_.push_prefix(std::move(first), std::move(rest));
        if (children.empty()) {
            output_.write("\n");
        } else {
            format_blocks(children, tight);
        }
        output_.pop_prefix();
    }

    // Each item's continuation lines align with the text after its own marker.
    void format_list(const List& list) {
        for (std::size_t index = 0; index < list.items.size(); ++index) {
            if (index > 0 && !list.tight) {
                output_.write("\n");
            }
            const auto marker = list.start ? std::to_string(*list.start + index) + "." : "-";
            const auto& children = list.items[index].children;
            const std::string indent(marker.size() + 1, ' ');
            // Spaces after a marker would become part of the marker, so an item
            // that starts with indentation starts on the line after its marker.
            if (!children.empty() && copied_with_indentation(children.front())) {
                output_.write(marker + "\n");
                format_container(indent, indent, children, list.tight);
            } else {
                format_container(marker + " ", indent, children, list.tight);
            }
        }
    }

    void format_block(const Block& block) {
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
                format_list(node);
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
