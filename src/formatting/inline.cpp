#include "formatting/inline.hpp"

#include "matching/inline.hpp"

#include <algorithm>
#include <stdexcept>
#include <type_traits>
#include <vector>

namespace blitz_md {
namespace {

enum class Star : unsigned char { ordinary, literal, delimiter };

struct InlineOutput {
    std::string bytes;
    std::vector<Star> stars;
    bool has_literal_star = false;
    bool after_soft_break = false;

    void write(std::string_view source, Star kind = Star::ordinary) {
        bytes.append(source);
        stars.resize(bytes.size(), kind);
    }

    void write_text(std::string_view source) {
        const auto start = bytes.size();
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

struct PreviousEmphasis {
    std::size_t kind = std::variant_npos;
    std::size_t width = 0;
};

void write_inlines(std::span<const Inline> children, InlineOutput& output,
                   PreviousEmphasis& previous,
                   std::size_t parent = std::variant_npos) {
    for (const auto& child : children) {
        const bool strip_leading = output.after_soft_break;
        output.after_soft_break = std::holds_alternative<SoftBreak>(child);
        std::visit([&](const auto& node) {
            using T = std::decay_t<decltype(node)>;
            if constexpr (std::is_same_v<T, Text>) {
                auto source = node.source;
                if (strip_leading) {
                    source.remove_prefix(std::min(source.size(), source.find_first_not_of(" \t")));
                    output.after_soft_break = source.empty();
                }
                if (!source.empty()) {
                    output.write_text(source);
                }
            } else if constexpr (std::is_same_v<T, Emphasis> || std::is_same_v<T, StrongEmphasis>) {
                constexpr auto size = std::is_same_v<T, Emphasis> ? 1 : 2;
                const bool nested = child.index() == parent;
                const auto marker = std::string_view("**", size);
                if (nested) {
                    output.after_soft_break = strip_leading;
                    write_inlines(node.children, output, previous, parent);
                    return;
                }
                auto contents = node.children;
                auto inner_kind = child.index();
                std::string_view inner_marker;
                // Wrappers over the same contents need at most one marker of each kind.
                while (contents.size() == 1) {
                    const auto& inner = contents.front();
                    if (const auto* emphasis = std::get_if<Emphasis>(&inner)) {
                        contents = emphasis->children;
                    } else if (const auto* strong = std::get_if<StrongEmphasis>(&inner)) {
                        contents = strong->children;
                    } else {
                        break;
                    }
                    inner_kind = inner.index();
                    if (inner_kind != child.index()) {
                        inner_marker = std::is_same_v<T, Emphasis> ? "**" : "*";
                    }
                }
                const auto width = marker.size() + inner_marker.size();
                const bool both_mixed = previous.width == 3 && width == 3;
                if (both_mixed || previous.kind == child.index()) {
                    // Coextensive wrappers on both spans share the whole boundary.
                    const auto shared_width = previous.width == width ? width : marker.size();
                    output.bytes.resize(output.bytes.size() - shared_width);
                    output.stars.resize(output.bytes.size());
                    output.write(std::string_view("***").substr(0, width - shared_width),
                                 Star::delimiter);
                } else {
                    output.write(marker, Star::delimiter);
                    output.write(inner_marker, Star::delimiter);
                }
                PreviousEmphasis previous_child;
                write_inlines(contents, output, previous_child, inner_kind);
                output.write(inner_marker, Star::delimiter);
                output.write(marker, Star::delimiter);
                previous = {child.index(), width};
            } else if constexpr (std::is_same_v<T, SoftBreak>) {
                output.write(" ");
            } else if constexpr (std::is_same_v<T, HardBreak>) {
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
                    output.write(line);
                }
                write_fence();
            } else if constexpr (std::is_same_v<T, VerbatimInline>) {
                for (const auto line : node.source) {
                    output.write(line);
                }
            } else {
                throw std::logic_error("unsupported inline node");
            }
        }, child);
        if (!std::holds_alternative<Emphasis>(child) &&
            !std::holds_alternative<StrongEmphasis>(child)) {
            previous = {};
        }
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
        }
    }
}

bool escape_conflicting_stars(InlineOutput& output) {
    std::pmr::monotonic_buffer_resource arena;
    std::vector<bool> is_text(output.bytes.size());
    mark_text(match_inline(output.bytes, arena), output.bytes, is_text);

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

void escape_literal_stars(InlineOutput& output) {
    while (output.has_literal_star && escape_conflicting_stars(output)) {
    }
}

} // namespace

void format_inline(std::span<const Inline> children, ByteOutput& output) {
    InlineOutput candidate;
    PreviousEmphasis previous;
    write_inlines(children, candidate, previous);
    escape_literal_stars(candidate);
    if (!candidate.bytes.empty()) {
        output.write(candidate.bytes);
    }
}

} // namespace blitz_md
