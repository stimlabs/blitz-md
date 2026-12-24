#include "formatting/blocks.hpp"
#include "formatting/inline.hpp"

#include <stdexcept>
#include <type_traits>

namespace blitz_md {
namespace {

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

void format_heading(const Heading& heading, ByteOutput& output) {
    constexpr std::string_view hashes = "######";
    output.write(hashes.substr(0, heading.level));
    if (!heading.children.empty()) {
        output.write(" ");
        format_inline(heading.children, output);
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

void format_block(const Block& block, ByteOutput& output) {
    std::visit([&](const auto& node) {
        using T = std::decay_t<decltype(node)>;
        if constexpr (std::is_same_v<T, Paragraph>) {
            format_inline(node.children, output);
            output.write("\n");
        } else if constexpr (std::is_same_v<T, Heading>) {
            format_heading(node, output);
        } else if constexpr (std::is_same_v<T, ThematicBreak>) {
            output.write("***\n");
        } else if constexpr (std::is_same_v<T, CodeBlock>) {
            format_code(node, output);
        } else if constexpr (std::is_same_v<T, HtmlBlock> ||
                             std::is_same_v<T, LinkReferenceDefinition> ||
                             std::is_same_v<T, FrontMatter>) {
            write_lines(node.lines, {}, output);
        } else {
            throw std::logic_error("unsupported block node");
        }
    }, block);
}

} // namespace

void format_document(const Document& document, ByteOutput& output) {
    bool first = true;
    for (const auto& block : document.blocks) {
        if (!first) {
            output.write("\n");
        }
        first = false;
        format_block(block, output);
    }
}

} // namespace blitz_md
