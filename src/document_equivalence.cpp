#include "document_equivalence.hpp"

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
                         bool input_open_at_eof = false, bool output_open_at_eof = false) {
    return compare_sequence(input, output, path, ".lines",
        [&](const auto& a, const auto& b, const auto& location) -> Difference {
            if (equal_source(a, b)) {
                return std::nullopt;
            }
            if (&a == &input.back() && &b == &output.back() &&
                ((input_open_at_eof && equal_with_added_line_ending(a, b)) ||
                 (output_open_at_eof && equal_with_added_line_ending(b, a)))) {
                return std::nullopt;
            }
            return location;
        });
}

// A text run can span several Text nodes and soft breaks. Keep the path of
// each contributing node so a mismatch still points into the original tree.
struct InlinePart {
    const Inline* node;
    std::string path;
};

const std::span<const Inline>* emphasis_children(const Inline& node) {
    if (const auto* emphasis = std::get_if<Emphasis>(&node)) {
        return &emphasis->children;
    }
    if (const auto* strong = std::get_if<StrongEmphasis>(&node)) {
        return &strong->children;
    }
    return nullptr;
}

void collect_parts(std::vector<InlinePart>& parts, std::span<const Inline> children,
                   const std::string& path, std::size_t parent = std::variant_npos) {
    for (std::size_t index = 0; index < children.size(); ++index) {
        const auto& child = children[index];
        auto location = indexed(path, ".inlines", index);
        if (child.index() == parent) {
            collect_parts(parts, *emphasis_children(child), location, parent);
        } else {
            parts.push_back({&child, std::move(location)});
        }
    }
}

std::vector<InlinePart> read_emphasis(const std::vector<InlinePart>& parts, std::size_t& index) {
    std::vector<InlinePart> children;
    const auto kind = parts[index].node->index();
    do {
        const auto& part = parts[index++];
        collect_parts(children, *emphasis_children(*part.node), part.path, kind);
    } while (index < parts.size() && parts[index].node->index() == kind);
    return children;
}

bool fully_wrapped(const std::vector<InlinePart>& children) {
    if (children.empty() || !emphasis_children(*children.front().node)) {
        return false;
    }
    const auto kind = children.front().node->index();
    return std::all_of(children.begin(), children.end(),
        [kind](const InlinePart& child) { return child.node->index() == kind; });
}

// Consecutive wrappers that cover the entire span commute and repeat idempotently.
void unwrap_emphasis(std::vector<InlinePart>& children) {
    while (fully_wrapped(children)) {
        std::size_t index = 0;
        children = read_emphasis(children, index);
    }
}

// Group spans covered by both kinds of emphasis regardless of wrapper order.
std::vector<InlinePart> read_mixed_emphasis(const std::vector<InlinePart>& parts,
                                          std::size_t& index) {
    std::vector<InlinePart> contents;
    while (index < parts.size() && emphasis_children(*parts[index].node)) {
        const auto& part = parts[index];
        std::vector<InlinePart> children;
        collect_parts(children, *emphasis_children(*part.node), part.path, part.node->index());
        if (!fully_wrapped(children)) {
            break;
        }
        unwrap_emphasis(children);
        for (auto& child : children) {
            contents.push_back(std::move(child));
        }
        ++index;
    }
    return contents;
}

struct TextRun {
    std::string bytes;
    std::vector<std::size_t> origins;
    std::size_t next = 0;
};

TextRun read_text(const std::vector<InlinePart>& parts, std::size_t start, bool after_hard_break,
                  bool trim_trailing) {
    TextRun run;
    run.next = start;
    bool strip_leading = after_hard_break;
    std::size_t soft_break_end = 0;
    for (; run.next < parts.size(); ++run.next) {
        const auto& node = *parts[run.next].node;
        if (const auto* text = std::get_if<Text>(&node)) {
            auto source = strip_leading ? trim_start(text->source) : text->source;
            if (!source.empty()) {
                strip_leading = false;
            }
            run.bytes += source;
            run.origins.resize(run.bytes.size(), run.next);
        } else if (std::holds_alternative<SoftBreak>(node)) {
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

char next_text_byte(std::string_view& source) {
    // Consume other escapes as pairs in the caller, so an escaped backslash
    // cannot be mistaken for the start of an asterisk escape.
    if (source.starts_with("\\*")) {
        source.remove_prefix(1);
    }
    return next_byte(source);
}

Difference compare_inlines(std::span<const Inline> input, std::span<const Inline> output,
                           const std::string& path, bool trim_trailing = false);

Difference compare_parts(const std::vector<InlinePart>& left, const std::vector<InlinePart>& right,
                         bool trim_trailing = false) {
    std::size_t i = 0, j = 0;
    bool after_hard_break = false;
    while (i < left.size() || j < right.size()) {
        const auto a = read_text(left, i, after_hard_break, trim_trailing);
        const auto b = read_text(right, j, after_hard_break, trim_trailing);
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
        if (emphasis_children(lhs) && emphasis_children(rhs)) {
            auto next_i = i;
            auto next_j = j;
            auto a_mixed = read_mixed_emphasis(left, next_i);
            auto b_mixed = read_mixed_emphasis(right, next_j);
            if (next_i != i && next_j != j &&
                (next_i - i > 1 || next_j - j > 1) &&
                !compare_parts(a_mixed, b_mixed)) {
                i = next_i;
                j = next_j;
                after_hard_break = false;
                continue;
            }
            auto a_children = read_emphasis(left, i);
            auto b_children = read_emphasis(right, j);
            if (fully_wrapped(a_children) && fully_wrapped(b_children)) {
                unwrap_emphasis(a_children);
                unwrap_emphasis(b_children);
            } else if (lhs.index() != rhs.index()) {
                return location;
            }
            if (auto difference = compare_parts(a_children, b_children)) {
                return difference;
            }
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
                return compare_lines(node.literal, other.literal, location + ".literal");
            } else if constexpr (std::is_same_v<T, Link> || std::is_same_v<T, Image>) {
                if (auto mismatch = compare_inlines(node.label, other.label, location + ".label")) {
                    return mismatch;
                }
                return compare_lines(node.target, other.target, location + ".target");
            } else if constexpr (std::is_same_v<T, VerbatimInline>) {
                return compare_lines(node.source, other.source, location);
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
                           const std::string& path, bool trim_trailing) {
    std::vector<InlinePart> left, right;
    collect_parts(left, input, path);
    collect_parts(right, output, path);
    return compare_parts(left, right, trim_trailing);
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
            return compare_inlines(a.children, b.children, location, row_end);
        });
    if (difference) {
        return difference;
    }
    if (!equal_source(row_source(input.after), row_source(output.after))) {
        return path + ".after";
    }
    return std::nullopt;
}

bool same_list_kind(const Block& a, const Block& b) {
    const auto* left = std::get_if<List>(&a);
    const auto* right = std::get_if<List>(&b);
    return left && right && left->start.has_value() == right->start.has_value();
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
                          const std::string& path, bool at_eof);

Difference compare_block(const Block& input, const Block& output, const std::string& path,
                         bool at_eof) {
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
            return compare_inlines(node.children, other.children, path, true);
        } else if constexpr (std::is_same_v<T, Blockquote>) {
            return compare_blocks(node.children, other.children, path, at_eof);
        } else if constexpr (std::is_same_v<T, List>) {
            if (node.start != other.start) {
                return path + ".start";
            }
            if (node.tight != other.tight) {
                return path + ".tight";
            }
            return compare_sequence(node.items, other.items, path, ".items",
                [&](const auto& a, const auto& b, const auto& location) {
                    const bool last = &a == &node.items.back() && &b == &other.items.back();
                    return compare_blocks(a.children, b.children, location, at_eof && last);
                });
        } else if constexpr (std::is_same_v<T, CodeBlock>) {
            if (node.fence.has_value() != other.fence.has_value()) {
                return path + ".fence";
            }
            bool input_open_at_eof = false;
            bool output_open_at_eof = false;
            if (node.fence) {
                const auto& a = *node.fence;
                const auto& b = *other.fence;
                if (!equal_source(a.opening, b.opening)) {
                    return path + ".fence.opening";
                }
                if (!equal_source(a.info, b.info)) {
                    return path + ".fence.info";
                }
                if (at_eof && a.closing != b.closing) {
                    input_open_at_eof = a.closing.empty() && equal_source(a.opening, b.closing);
                    output_open_at_eof = b.closing.empty() && equal_source(b.opening, a.closing);
                }
            }
            if (auto difference = compare_lines(node.literal, other.literal, path + ".literal",
                                                input_open_at_eof, output_open_at_eof)) {
                return difference;
            }
            if (node.fence && !equal_source(node.fence->closing, other.fence->closing) &&
                !input_open_at_eof && !output_open_at_eof) {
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
                          const std::string& path, bool at_eof) {
    std::size_t i = 0, j = 0;
    for (; i < input.size() && j < output.size(); ++i, ++j) {
        if (i > 0 && j > 0 && j + 1 < output.size() && is_list_separator(output[j]) &&
            same_list_kind(input[i - 1], input[i]) && same_list_kind(output[j - 1], output[j + 1])) {
            ++j;
        }
        const bool last = i + 1 == input.size() && j + 1 == output.size();
        if (auto mismatch = compare_block(input[i], output[j], indexed(path, ".blocks", i),
                                          at_eof && last)) {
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
    return compare_blocks(input.blocks, output.blocks, "document", true);
}

} // namespace blitz_md
