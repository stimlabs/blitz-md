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
    // Where each line after a hard break starts in bytes.
    std::vector<std::size_t> hard_break_line_starts;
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

    // Inserts a backslash before the byte at offset, which is literal text.
    void escape(std::size_t offset) {
        bytes.insert(offset, 1, '\\');
        stars.insert(stars.begin() + static_cast<std::ptrdiff_t>(offset), Star::ordinary);
        stars[offset + 1] = Star::ordinary;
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
bool needs_escape_after_hard_break(const InlineOutput& output, std::size_t from);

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
        // An escape added inside the label would also change the label.
        if (normalize_link_label(formatted) != normalize_link_label(source) ||
            needs_escape_after_hard_break(output, label_start)) {
            output.bytes.resize(label_start);
            output.stars.resize(label_start);
            std::erase_if(output.hard_break_line_starts,
                          [&](const std::size_t start) { return start > label_start; });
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
                output.hard_break_line_starts.push_back(output.bytes.size());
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

bool blank(std::string_view line) {
    return line.find_first_not_of(" \t") == std::string_view::npos;
}

bool thematic_break(std::string_view line) {
    const char marker = line.front();
    if (marker != '*' && marker != '-' && marker != '_') {
        return false;
    }
    std::size_t count = 0;
    for (const char byte : line) {
        if (byte == marker) {
            ++count;
        } else if (byte != ' ' && byte != '\t') {
            return false;
        }
    }
    return count >= 3;
}

bool setext_underline(std::string_view line) {
    const char marker = line.front();
    if (marker != '=' && marker != '-') {
        return false;
    }
    return blank(line.substr(std::min(line.find_first_not_of(marker), line.size())));
}

// Whether a list marker of the given length starts the line. A list item that
// interrupts a paragraph can't be empty.
bool list_item(std::string_view line, std::size_t marker_size, bool interrupts_paragraph) {
    const auto rest = line.substr(marker_size);
    if (!rest.empty() && rest.front() != ' ' && rest.front() != '\t') {
        return false;
    }
    return !interrupts_paragraph || !blank(rest);
}

// Returns the offset of the byte to escape so that the line, written at the
// start of a paragraph or after a hard break, can't start a block, or npos.
// Only blocks that joining lines or adding container prefixes and blank
// lines can create are considered.
std::size_t block_syntax_offset(std::string_view line, bool interrupts_paragraph) {
    constexpr auto none = std::string_view::npos;
    if (indent_columns(line) >= code_indent) {
        return none;
    }
    const auto indent = line.find_first_not_of(" \t");
    if (indent == none) {
        return none;
    }
    line.remove_prefix(indent);
    if (thematic_break(line) || (interrupts_paragraph && setext_underline(line))) {
        return indent;
    }
    if ((line.front() == '-' || line.front() == '+' || line.front() == '*') &&
        list_item(line, 1, interrupts_paragraph)) {
        return indent;
    }
    // CommonMark accepts at most nine digits, and only 1 can interrupt a paragraph.
    const auto digits = std::min(line.find_first_not_of("0123456789"), line.size());
    if (digits == 0 || digits > 9 || digits == line.size() ||
        (line[digits] != '.' && line[digits] != ')')) {
        return none;
    }
    const auto number = line.substr(0, digits);
    const bool starts_at_one = number.find_first_not_of('0') + 1 == digits && number.back() == '1';
    if ((interrupts_paragraph && !starts_at_one) ||
        !list_item(line, digits + 1, interrupts_paragraph)) {
        return none;
    }
    return indent + digits;
}

std::size_t line_start_escape_offset(const InlineOutput& output, std::size_t start,
                                     bool interrupts_paragraph) {
    const auto line = std::string_view(output.bytes).substr(start);
    return block_syntax_offset(line.substr(0, line.find('\n')), interrupts_paragraph);
}

bool needs_escape_after_hard_break(const InlineOutput& output, std::size_t from) {
    return std::ranges::any_of(output.hard_break_line_starts, [&](const std::size_t start) {
        return start > from &&
               line_start_escape_offset(output, start, true) != std::string_view::npos;
    });
}

void escape_line_start(InlineOutput& output, std::size_t start, bool interrupts_paragraph) {
    const auto offset = line_start_escape_offset(output, start, interrupts_paragraph);
    if (offset != std::string_view::npos) {
        output.escape(start + offset);
    }
}

// Joined lines can start a block at the start of a paragraph or after a hard
// break, where a paragraph would otherwise continue.
void escape_block_syntax(InlineOutput& output) {
    const auto& starts = output.hard_break_line_starts;
    for (auto start = starts.rbegin(); start != starts.rend(); ++start) {
        escape_line_start(output, *start, true);
    }
    escape_line_start(output, 0, false);
}

// A run of hashes after a space at the end of a heading would close it.
void escape_closing_hashes(InlineOutput& output) {
    const auto run = output.bytes.find_last_not_of('#') + 1;
    if (run < output.bytes.size() &&
        (run == 0 || output.bytes[run - 1] == ' ' || output.bytes[run - 1] == '\t')) {
        output.escape(run);
    }
}

// Where the inline content is written, which decides the escapes it needs.
enum class Context { paragraph, heading, table_cell, row_start_cell };

void write_formatted(std::span<const Inline> children, ByteOutput& output,
                     const LinkReferenceLabels& references, Context context) {
    InlineOutput candidate;
    candidate.single_line = context != Context::paragraph;
    write_inlines(detail::collect_inlines(children), candidate);
    if (context == Context::paragraph) {
        escape_block_syntax(candidate);
    } else if (context == Context::heading) {
        escape_closing_hashes(candidate);
    } else if (context == Context::row_start_cell) {
        // A header row written after a blank line, rather than as a paragraph's
        // continuation line, could otherwise start a list item.
        escape_line_start(candidate, 0, false);
    }
    escape_literal_stars(candidate, references);
    if (!candidate.bytes.empty()) {
        output.write(candidate.bytes);
    }
}

} // namespace

void format_inline(std::span<const Inline> children, ByteOutput& output,
                   const LinkReferenceLabels& references) {
    write_formatted(children, output, references, Context::paragraph);
}

void format_inline_on_one_line(std::span<const Inline> children, ByteOutput& output,
                               const LinkReferenceLabels& references) {
    write_formatted(children, output, references, Context::heading);
}

void format_inline_in_cell(std::span<const Inline> children, ByteOutput& output,
                           const LinkReferenceLabels& references, bool starts_row) {
    write_formatted(children, output, references,
                    starts_row ? Context::row_start_cell : Context::table_cell);
}

} // namespace blitz_md
