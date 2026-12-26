#include "formatting/inline.hpp"

#include "inline_emphasis.hpp"

#include <algorithm>
#include <stdexcept>
#include <type_traits>
#include <vector>

namespace blitz_md {
namespace {

constexpr std::size_t code_indent = 4;

// Measures leading whitespace with tab stops every four columns.
std::size_t indent_columns(std::string_view source) {
    std::size_t columns = 0;
    for (const char byte : source) {
        if (byte == ' ') {
            ++columns;
        } else if (byte == '\t') {
            columns += 4 - columns % 4;
        } else {
            break;
        }
    }
    return columns;
}

enum class Star : unsigned char { ordinary, literal, delimiter };

struct InlineOutput {
    std::string bytes;
    std::vector<Star> stars;
    bool has_literal_star = false;
    bool after_soft_break = false;
    bool after_hard_break = false;
    // Headings end at their line ending, so they write each line break as a space.
    bool single_line = false;

    void write(std::string_view source, Star kind = Star::ordinary) {
        bytes.append(source);
        stars.resize(bytes.size(), kind);
    }

    // Writes a source line with its CRLF, CR, or LF ending, if any, as LF,
    // or as a space on a single line.
    void write_line(std::string_view line) {
        const auto content = line.substr(0, line.find_first_of("\r\n"));
        write(content);
        if (content.size() < line.size()) {
            write(single_line ? " " : "\n");
        }
    }

    void write_text(std::string_view source) {
        const std::size_t start = bytes.size();
        write(source);
        for (std::size_t i = 0; i < source.size(); ++i) {
            if (source[i] == '\\' && i + 1 < source.size() &&
                (source[i + 1] == '\\' || source[i + 1] == '*')) {
                ++i;
            } else if (source[i] == '*') {
                stars[start + i] = Star::literal;
                has_literal_star = true;
            }
        }
    }
};

void write_inlines(const std::vector<detail::InlinePart>& children, InlineOutput& output);

std::string join_lines(std::span<const std::string_view> lines) {
    std::string result;
    for (const auto line : lines) {
        result += line;
    }
    return result;
}

void write_link(std::string_view opening, std::span<const Inline> label,
                std::span<const std::string_view> target,
                std::span<const std::string_view> reference_label, InlineOutput& output) {
    output.write(opening);
    const auto label_start = output.bytes.size();
    output.after_soft_break = false;
    output.after_hard_break = false;
    write_inlines(detail::collect_inlines(label), output);
    // A collapsed or shortcut reference must keep naming the same definition.
    if (!reference_label.empty()) {
        const auto source = join_lines(reference_label);
        const auto formatted = std::string_view(output.bytes).substr(label_start);
        if (normalize_link_label(formatted) != normalize_link_label(source)) {
            output.bytes.resize(label_start);
            output.stars.resize(label_start);
            for (const auto line : reference_label) {
                output.write_line(line);
            }
        }
    }
    output.write("]");
    for (const auto line : target) {
        output.write_line(line);
    }
    output.after_soft_break = false;
    output.after_hard_break = false;
}

void write_inlines(const std::vector<detail::InlinePart>& children, InlineOutput& output) {
    for (const auto& part : children) {
        if (part.styles) {
            const auto marker = std::string_view("***").substr(0, part.styles);
            output.after_soft_break = false;
            output.after_hard_break = false;
            output.write(marker, Star::delimiter);
            write_inlines(part.children, output);
            output.write(marker, Star::delimiter);
            output.after_soft_break = false;
            output.after_hard_break = false;
            continue;
        }

        const auto& child = *part.node;
        const bool previous_soft_break = output.after_soft_break;
        const bool previous_hard_break = output.after_hard_break;
        output.after_soft_break = std::holds_alternative<SoftBreak>(child);
        output.after_hard_break = std::holds_alternative<HardBreak>(child);
        std::visit([&](const auto& node) {
            using T = std::decay_t<decltype(node)>;
            if constexpr (std::is_same_v<T, Text>) {
                auto source = node.source;
                // After a hard break, keep whitespace only where removing it could
                // start a block, which takes at least the indentation of code.
                if (previous_soft_break ||
                    (previous_hard_break && indent_columns(source) < code_indent)) {
                    source.remove_prefix(std::min(source.size(), source.find_first_not_of(" \t")));
                    if (source.empty()) {
                        output.after_soft_break = previous_soft_break;
                        output.after_hard_break = previous_hard_break;
                    }
                }
                if (!source.empty()) {
                    output.write_text(source);
                }
            } else if constexpr (std::is_same_v<T, SoftBreak>) {
                output.write(" ");
            } else if constexpr (std::is_same_v<T, HardBreak>) {
                // On a single line, a hard break becomes a soft break, and the
                // literal backslash before a space-spelled break needs no escape.
                if (output.single_line) {
                    output.write(" ");
                    output.after_soft_break = true;
                    output.after_hard_break = false;
                    return;
                }
                if (node.escape_preceding_backslash) {
                    output.write("\\");
                }
                output.write("\\\n");
            } else if constexpr (std::is_same_v<T, CodeSpan>) {
                constexpr std::string_view backticks = "````````````````";
                const auto write_fence = [&] {
                    auto remaining = node.fence_size;
                    while (remaining > 0) {
                        const auto count = std::min(remaining, backticks.size());
                        output.write(backticks.substr(0, count));
                        remaining -= count;
                    }
                };
                write_fence();
                for (const auto line : node.literal) {
                    output.write_line(line);
                }
                write_fence();
            } else if constexpr (std::is_same_v<T, Link>) {
                write_link("[", node.label, node.target, node.reference_label, output);
            } else if constexpr (std::is_same_v<T, Image>) {
                write_link("![", node.label, node.target, node.reference_label, output);
            } else if constexpr (std::is_same_v<T, VerbatimInline>) {
                for (const auto line : node.source) {
                    output.write_line(line);
                }
            } else {
                throw std::logic_error("unsupported inline node");
            }
        }, child);
    }
}

void mark_text(std::span<const Inline> nodes, std::string_view source,
               std::vector<bool>& is_text) {
    for (const auto& node : nodes) {
        if (const auto* text = std::get_if<Text>(&node)) {
            const auto start = text->source.data() - source.data();
            std::fill_n(is_text.begin() + start, text->source.size(), true);
        } else if (const auto* emphasis = std::get_if<Emphasis>(&node)) {
            mark_text(emphasis->children, source, is_text);
        } else if (const auto* strong = std::get_if<StrongEmphasis>(&node)) {
            mark_text(strong->children, source, is_text);
        } else if (const auto* link = std::get_if<Link>(&node)) {
            mark_text(link->label, source, is_text);
        } else if (const auto* image = std::get_if<Image>(&node)) {
            mark_text(image->label, source, is_text);
        }
    }
}

bool escape_conflicting_stars(InlineOutput& output, const LinkReferenceLabels& references) {
    std::pmr::monotonic_buffer_resource arena;
    std::vector<bool> is_text(output.bytes.size());
    mark_text(match_inline(output.bytes, arena, references), output.bytes, is_text);

    for (std::size_t start = 0; start < output.stars.size();) {
        if (output.stars[start] == Star::ordinary) {
            ++start;
            continue;
        }

        // A literal can also prevent a neighboring marker from matching.
        auto first_literal = output.stars.size();
        auto consumed_literal = output.stars.size();
        bool unmatched_marker = false;
        auto end = start;
        for (; end < output.stars.size() && output.stars[end] != Star::ordinary; ++end) {
            if (output.stars[end] == Star::literal) {
                first_literal = std::min(first_literal, end);
                if (!is_text[end]) {
                    consumed_literal = std::min(consumed_literal, end);
                }
            } else {
                unmatched_marker |= is_text[end];
            }
        }

        const auto escape = consumed_literal != output.stars.size() ? consumed_literal
            : unmatched_marker ? first_literal : output.stars.size();
        if (escape != output.stars.size()) {
            output.bytes.insert(escape, 1, '\\');
            output.stars[escape] = Star::ordinary;
            output.stars.insert(output.stars.begin() + escape, Star::ordinary);
            return true;
        }
        start = end;
    }
    return false;
}

void escape_literal_stars(InlineOutput& output, const LinkReferenceLabels& references) {
    while (output.has_literal_star && escape_conflicting_stars(output, references)) {
    }
}

void write_formatted(std::span<const Inline> children, ByteOutput& output,
                     const LinkReferenceLabels& references, bool single_line) {
    InlineOutput candidate;
    candidate.single_line = single_line;
    write_inlines(detail::collect_inlines(children), candidate);
    escape_literal_stars(candidate, references);
    if (!candidate.bytes.empty()) {
        output.write(candidate.bytes);
    }
}

} // namespace

void format_inline(std::span<const Inline> children, ByteOutput& output,
                   const LinkReferenceLabels& references) {
    write_formatted(children, output, references, false);
}

void format_inline_on_one_line(std::span<const Inline> children, ByteOutput& output,
                               const LinkReferenceLabels& references) {
    write_formatted(children, output, references, true);
}

} // namespace blitz_md
