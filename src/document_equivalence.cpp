#include "document_equivalence.hpp"

#include "inline_emphasis.hpp"

#include <algorithm>
#include <type_traits>
#include <vector>

namespace blitz_md {
namespace {

using Difference = std::optional<std::string>;

bool horizontal_space(char byte) {
    return byte == ' ' || byte == '\t';
}

std::string_view trim_end(std::string_view source) {
    while (!source.empty() && horizontal_space(source.back())) {
        source.remove_suffix(1);
    }
    return source;
}

std::string_view trim_start(std::string_view source) {
    while (!source.empty() && horizontal_space(source.front())) {
        source.remove_prefix(1);
    }
    return source;
}

char next_byte(std::string_view& source) {
    const char byte = source.front();
    source.remove_prefix(1);
    if (byte == '\r') {
        if (source.starts_with('\n')) {
            source.remove_prefix(1);
        }
        return '\n';
    }
    return byte;
}

bool equal_source(std::string_view input, std::string_view output) {
    if (input == output) {
        return true;
    }
    while (!input.empty() && !output.empty()) {
        if (next_byte(input) != next_byte(output)) {
            return false;
        }
    }
    return input.empty() && output.empty();
}

bool equal_with_added_line_ending(std::string_view open, std::string_view closed) {
    if (open.ends_with('\r') || open.ends_with('\n')) {
        return false;
    }
    if (closed.ends_with("\r\n")) {
        closed.remove_suffix(2);
    } else if (closed.ends_with('\r') || closed.ends_with('\n')) {
        closed.remove_suffix(1);
    } else {
        return false;
    }
    return equal_source(open, closed);
}

std::string indexed(const std::string& path, std::string_view field, std::size_t index) {
    return path + std::string(field) + '[' + std::to_string(index) + ']';
}

template<class T, class Compare>
Difference compare_sequence(std::span<const T> input, std::span<const T> output,
                            const std::string& path, std::string_view field, Compare compare) {
    std::size_t index = 0;
    for (; index < input.size() && index < output.size(); ++index) {
        if (auto difference = compare(input[index], output[index], indexed(path, field, index))) {
            return difference;
        }
    }
    if (input.size() != output.size()) {
        return indexed(path, field, index);
    }
    return std::nullopt;
}

Difference compare_lines(std::span<const std::string_view> input,
                         std::span<const std::string_view> output, const std::string& path,
                         bool input_open = false, bool output_open = false) {
    return compare_sequence(input, output, path, ".lines",
        [&](const auto& a, const auto& b, const auto& location) -> Difference {
            if (equal_source(a, b)) {
                return std::nullopt;
            }
            if (&a == &input.back() && &b == &output.back() &&
                ((input_open && equal_with_added_line_ending(a, b)) ||
                 (output_open && equal_with_added_line_ending(b, a)))) {
                return std::nullopt;
            }
            return location;
        });
}

// Joins lines with each line ending as a space, as a heading's formatted form has them.
std::string join_on_one_line(std::span<const std::string_view> lines) {
    std::string result;
    for (const auto line : lines) {
        const auto content = line.substr(0, line.find_first_of("\r\n"));
        result += content;
        if (content.size() < line.size()) {
            result += ' ';
        }
    }
    return result;
}

// In a heading, line breaks inside a node count as spaces, because headings
// are written on one line.
Difference compare_node_lines(std::span<const std::string_view> input,
                              std::span<const std::string_view> output, const std::string& path,
                              bool single_line) {
    if (single_line) {
        if (join_on_one_line(input) != join_on_one_line(output)) {
            return path;
        }
        return std::nullopt;
    }
    return compare_lines(input, output, path);
}

using detail::InlinePart;

struct TextRun {
    std::string bytes;
    std::vector<std::size_t> origins;
    std::size_t next = 0;
};

// On a single line, hard breaks compare like soft breaks, as spaces.
TextRun read_text(const std::vector<InlinePart>& parts, std::size_t start, bool after_hard_break,
                  bool trim_trailing, bool single_line) {
    TextRun run;
    run.next = start;
    bool strip_leading = after_hard_break;
    std::size_t soft_break_end = 0;
    for (; run.next < parts.size(); ++run.next) {
        if (parts[run.next].styles) {
            break;
        }
        const auto& node = *parts[run.next].node;
        if (const auto* text = std::get_if<Text>(&node)) {
            auto source = strip_leading ? trim_start(text->source) : text->source;
            if (!source.empty()) {
                strip_leading = false;
            }
            run.bytes += source;
            run.origins.resize(run.bytes.size(), run.next);
        } else if (std::holds_alternative<SoftBreak>(node) ||
                   (single_line && std::holds_alternative<HardBreak>(node))) {
            const auto tail = std::string_view(run.bytes).substr(soft_break_end);
            run.bytes.resize(soft_break_end + trim_end(tail).size());
            run.origins.resize(run.bytes.size());
            run.bytes += ' ';
            run.origins.push_back(run.next);
            soft_break_end = run.bytes.size();
            strip_leading = true;
        } else {
            if (const auto* hard = std::get_if<HardBreak>(&node);
                hard && hard->escape_preceding_backslash) {
                // Compare the literal backslash in its escaped form before the marker.
                run.bytes += '\\';
                run.origins.push_back(run.next);
            }
            break;
        }
    }
    if (trim_trailing && run.next == parts.size()) {
        run.bytes.resize(trim_end(run.bytes).size());
    }
    return run;
}

// The characters the formatter escapes where Markdown would read them as
// emphasis or block syntax.
bool formatter_escape(std::string_view source) {
    return source.size() >= 2 && source.front() == '\\' &&
           std::string_view("*.)+-_=#").find(source[1]) != std::string_view::npos;
}

char next_text_byte(std::string_view& source) {
    // Consume other escapes as pairs in the caller, so an escaped backslash
    // cannot be mistaken for the start of an added escape.
    if (formatter_escape(source)) {
        source.remove_prefix(1);
    }
    return next_byte(source);
}

Difference compare_inlines(std::span<const Inline> input, std::span<const Inline> output,
                           const std::string& path, bool single_line, bool trim_trailing = false);

Difference compare_parts(const std::vector<InlinePart>& left, const std::vector<InlinePart>& right,
                         bool single_line, bool trim_trailing = false) {
    std::size_t i = 0, j = 0;
    bool after_hard_break = false;
    while (i < left.size() || j < right.size()) {
        const auto a = read_text(left, i, after_hard_break, trim_trailing, single_line);
        const auto b = read_text(right, j, after_hard_break, trim_trailing, single_line);
        std::string_view a_bytes = a.bytes, b_bytes = b.bytes;
        bool a_escaped = false, b_escaped = false;
        while (!a_bytes.empty() && !b_bytes.empty()) {
            const auto offset = a.bytes.size() - a_bytes.size();
            const char a_byte = a_escaped ? next_byte(a_bytes) : next_text_byte(a_bytes);
            const char b_byte = b_escaped ? next_byte(b_bytes) : next_text_byte(b_bytes);
            if (a_byte != b_byte) {
                return left[a.origins[offset]].path;
            }
            a_escaped = !a_escaped && a_byte == '\\';
            b_escaped = !b_escaped && b_byte == '\\';
        }
        if (!a_bytes.empty()) {
            return left[a.origins[a.bytes.size() - a_bytes.size()]].path;
        }
        if (!b_bytes.empty()) {
            return a.next < left.size() ? left[a.next].path
                                       : right[b.origins[b.bytes.size() - b_bytes.size()]].path;
        }

        i = a.next;
        j = b.next;
        if (i == left.size() || j == right.size()) {
            if (i < left.size()) {
                return left[i].path;
            }
            if (j < right.size()) {
                return right[j].path;
            }
            break;
        }

        const auto& lhs = *left[i].node;
        const auto& rhs = *right[j].node;
        const auto& location = left[i].path;
        if (left[i].styles != right[j].styles) {
            return location;
        }
        if (left[i].styles) {
            if (auto difference = compare_parts(left[i].children, right[j].children, single_line)) {
                return difference;
            }
            ++i;
            ++j;
            after_hard_break = false;
            continue;
        }
        if (lhs.index() != rhs.index()) {
            return location;
        }
        auto difference = std::visit([&](const auto& node) -> Difference {
            using T = std::decay_t<decltype(node)>;
            const auto& other = std::get<T>(rhs);
            if constexpr (std::is_same_v<T, CodeSpan>) {
                return compare_node_lines(node.literal, other.literal, location + ".literal",
                                          single_line);
            } else if constexpr (std::is_same_v<T, Link> || std::is_same_v<T, Image>) {
                if (auto mismatch = compare_inlines(node.label, other.label, location + ".label",
                                                    single_line)) {
                    return mismatch;
                }
                return compare_node_lines(node.target, other.target, location + ".target",
                                          single_line);
            } else if constexpr (std::is_same_v<T, VerbatimInline>) {
                return compare_node_lines(node.source, other.source, location, single_line);
            }
            return std::nullopt;
        }, lhs);
        if (difference) {
            return difference;
        }
        after_hard_break = std::holds_alternative<HardBreak>(lhs);
        ++i;
        ++j;
    }
    return std::nullopt;
}

Difference compare_inlines(std::span<const Inline> input, std::span<const Inline> output,
                           const std::string& path, bool single_line, bool trim_trailing) {
    return compare_parts(detail::collect_inlines(input, path),
                         detail::collect_inlines(output, path), single_line, trim_trailing);
}

std::string row_source(std::string_view source) {
    const auto ending = source.find_last_not_of("\r\n");
    const auto suffix = ending == std::string_view::npos ? 0 : ending + 1;
    std::string result(trim_end(source.substr(0, suffix)));
    result += source.substr(suffix);
    return result;
}

Difference compare_row(const TableRow& input, const TableRow& output, const std::string& path) {
    auto difference = compare_sequence(input.cells, output.cells, path, ".cells",
        [&](const auto& a, const auto& b, const auto& location) -> Difference {
            if (!equal_source(a.before, b.before)) {
                return location + ".before";
            }
            const bool row_end = &a == &input.cells.back() && &b == &output.cells.back() &&
                input.after.find_first_not_of(" \t\r\n") == std::string_view::npos &&
                output.after.find_first_not_of(" \t\r\n") == std::string_view::npos;
            return compare_inlines(a.children, b.children, location, false, row_end);
        });
    if (difference) {
        return difference;
    }
    if (!equal_source(row_source(input.after), row_source(output.after))) {
        return path + ".after";
    }
    return std::nullopt;
}

bool indented_first_line(std::span<const std::string_view> lines) {
    return !lines.empty() && !lines.front().empty() && horizontal_space(lines.front().front());
}

// Whether next would continue the list block without a separator between them:
// a list of the same kind, or a block whose first line is indented.
bool continues_list(const Block& block, const Block& next) {
    const auto* list = std::get_if<List>(&block);
    if (!list) {
        return false;
    }
    return std::visit([&](const auto& node) {
        using T = std::decay_t<decltype(node)>;
        if constexpr (std::is_same_v<T, List>) {
            return node.start.has_value() == list->start.has_value();
        } else if constexpr (std::is_same_v<T, CodeBlock>) {
            return !node.fence.has_value();
        } else if constexpr (std::is_same_v<T, HtmlBlock> ||
                             std::is_same_v<T, LinkReferenceDefinition>) {
            return indented_first_line(node.lines);
        }
        return false;
    }, next);
}

bool is_list_separator(const Block& block) {
    const auto* html = std::get_if<HtmlBlock>(&block);
    if (!html || html->lines.size() != 1) {
        return false;
    }
    const auto line = html->lines.front();
    return line == "<!-- -->" || line == "<!-- -->\n" ||
           line == "<!-- -->\r" || line == "<!-- -->\r\n";
}

Difference compare_blocks(std::span<const Block> input, std::span<const Block> output,
                          const std::string& path);

// A block at the end of its container can be a fenced code block that the
// container's end closes, which the formatter writes with a closing fence.
Difference compare_block(const Block& input, const Block& output, const std::string& path,
                         bool at_end) {
    if (input.index() != output.index()) {
        return path;
    }
    return std::visit([&](const auto& node) -> Difference {
        using T = std::decay_t<decltype(node)>;
        const auto& other = std::get<T>(output);
        if constexpr (std::is_same_v<T, Paragraph> || std::is_same_v<T, Heading>) {
            if constexpr (std::is_same_v<T, Heading>) {
                if (node.level != other.level) {
                    return path + ".level";
                }
            }
            return compare_inlines(node.children, other.children, path,
                                   std::is_same_v<T, Heading>, true);
        } else if constexpr (std::is_same_v<T, Blockquote>) {
            return compare_blocks(node.children, other.children, path);
        } else if constexpr (std::is_same_v<T, List>) {
            if (node.start != other.start) {
                return path + ".start";
            }
            if (node.tight != other.tight) {
                return path + ".tight";
            }
            return compare_sequence(node.items, other.items, path, ".items",
                [&](const auto& a, const auto& b, const auto& location) {
                    return compare_blocks(a.children, b.children, location);
                });
        } else if constexpr (std::is_same_v<T, CodeBlock>) {
            if (node.fence.has_value() != other.fence.has_value()) {
                return path + ".fence";
            }
            bool input_open = false;
            bool output_open = false;
            if (node.fence) {
                const auto& a = *node.fence;
                const auto& b = *other.fence;
                if (!equal_source(a.opening, b.opening)) {
                    return path + ".fence.opening";
                }
                if (!equal_source(a.info, b.info)) {
                    return path + ".fence.info";
                }
                if (at_end && a.closing != b.closing) {
                    input_open = a.closing.empty() && equal_source(a.opening, b.closing);
                    output_open = b.closing.empty() && equal_source(b.opening, a.closing);
                }
            }
            if (auto difference = compare_lines(node.literal, other.literal, path + ".literal",
                                                input_open, output_open)) {
                return difference;
            }
            if (node.fence && !equal_source(node.fence->closing, other.fence->closing) &&
                !input_open && !output_open) {
                return path + ".fence.closing";
            }
            return std::nullopt;
        } else if constexpr (std::is_same_v<T, Table>) {
            if (auto difference = compare_row(node.header, other.header, path + ".header")) {
                return difference;
            }
            if (!equal_source(row_source(node.delimiter), row_source(other.delimiter))) {
                return path + ".delimiter";
            }
            return compare_sequence(node.rows, other.rows, path, ".rows", compare_row);
        } else if constexpr (!std::is_same_v<T, ThematicBreak>) {
            return compare_lines(node.lines, other.lines, path);
        }
        return std::nullopt;
    }, input);
}

Difference compare_blocks(std::span<const Block> input, std::span<const Block> output,
                          const std::string& path) {
    std::size_t i = 0, j = 0;
    for (; i < input.size() && j < output.size(); ++i, ++j) {
        if (i > 0 && j > 0 && j + 1 < output.size() && is_list_separator(output[j]) &&
            continues_list(input[i - 1], input[i]) &&
            continues_list(output[j - 1], output[j + 1])) {
            ++j;
        }
        const bool last = i + 1 == input.size() && j + 1 == output.size();
        if (auto mismatch = compare_block(input[i], output[j], indexed(path, ".blocks", i),
                                          last)) {
            return mismatch;
        }
    }
    if (i < input.size() || j < output.size()) {
        return indexed(path, ".blocks", i);
    }
    return std::nullopt;
}

} // namespace

std::optional<std::string> document_difference(const Document& input, const Document& output) {
    return compare_blocks(input.blocks, output.blocks, "document");
}

} // namespace blitz_md
