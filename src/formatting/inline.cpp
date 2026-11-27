#include "formatting/inline.hpp"

#include "document_equivalence.hpp"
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
    bool has_underscore_marker = false;
    bool use_source_markers = false;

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

void write_inlines(std::span<const Inline> children, InlineOutput& output,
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
                const bool underscore = output.use_source_markers && node.source_marker == '_';
                const auto marker = std::string_view(underscore ? "__" : "**", size);
                const auto kind = underscore ? Star::ordinary : Star::delimiter;
                output.has_underscore_marker |= node.source_marker == '_';
                const bool nested = child.index() == parent;
                if (!nested) {
                    output.write(marker, kind);
                } else {
                    output.after_soft_break = strip_leading;
                }
                write_inlines(node.children, output, child.index());
                if (!nested) {
                    output.write(marker, kind);
                }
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

    InlineOutput escaped;
    escaped.has_underscore_marker = output.has_underscore_marker;
    bool changed = false;
    for (std::size_t start = 0; start < output.bytes.size();) {
        if (output.stars[start] == Star::ordinary) {
            const auto first = output.stars.begin() + start;
            const auto next = std::find_if(first, output.stars.end(),
                                           [](Star kind) { return kind != Star::ordinary; });
            const auto size = static_cast<std::size_t>(next - first);
            escaped.write(std::string_view(output.bytes).substr(start, size));
            start += size;
            continue;
        }
        // A literal can also prevent a neighboring emitted marker from matching
        // by making its run too long or changing its flanking characters.
        auto end = start;
        bool conflict = false;
        while (end < output.bytes.size() && output.stars[end] != Star::ordinary) {
            conflict |= is_text[end] != (output.stars[end] == Star::literal);
            ++end;
        }
        for (; start < end; ++start) {
            const auto star = output.stars[start];
            if (conflict && star == Star::literal) {
                escaped.write("\\");
                escaped.write("*");
                changed = true;
            } else {
                escaped.write("*", star);
                escaped.has_literal_star |= star == Star::literal;
            }
        }
    }
    if (changed) {
        output = std::move(escaped);
    }
    return changed;
}

void escape_literal_stars(InlineOutput& output) {
    while (output.has_literal_star && escape_conflicting_stars(output)) {
    }
}

bool preserves_structure(std::span<const Inline> children, const std::string& bytes) {
    Document original{""};
    Document formatted{bytes};
    const Block before = Paragraph{children};
    const Block after = Paragraph{match_inline(formatted.input, formatted.arena)};
    original.blocks = std::span(&before, 1);
    formatted.blocks = std::span(&after, 1);
    return !document_difference(original, formatted);
}

} // namespace

void format_inline(std::span<const Inline> children, ByteOutput& output) {
    InlineOutput candidate;
    write_inlines(children, candidate);
    escape_literal_stars(candidate);
    // Touching delimiters can coalesce into a run with a different parse.
    if (candidate.has_underscore_marker && !preserves_structure(children, candidate.bytes)) {
        candidate = {};
        candidate.use_source_markers = true;
        write_inlines(children, candidate);
        escape_literal_stars(candidate);
    }
    if (!candidate.bytes.empty()) {
        output.write(candidate.bytes);
    }
}

} // namespace blitz_md
