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
    std::size_t underscore_markers = 0;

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
                   const std::vector<bool>& use_source_markers,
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
                bool underscore = false;
                if (!nested && node.source_marker == '_') {
                    const auto index = output.underscore_markers++;
                    underscore = index < use_source_markers.size() && use_source_markers[index];
                }
                const auto marker = std::string_view(underscore ? "__" : "**", size);
                const auto kind = underscore ? Star::ordinary : Star::delimiter;
                if (!nested) {
                    output.write(marker, kind);
                } else {
                    output.after_soft_break = strip_leading;
                }
                write_inlines(node.children, output, use_source_markers, child.index());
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
    const auto render = [&](const std::vector<bool>& use_source_markers) {
        InlineOutput candidate;
        write_inlines(children, candidate, use_source_markers);
        escape_literal_stars(candidate);
        return candidate;
    };

    auto candidate = render({});
    // Touching delimiters can coalesce into a run with a different parse.
    if (candidate.underscore_markers && !preserves_structure(children, candidate.bytes)) {
        std::vector<bool> use_source_markers(candidate.underscore_markers, true);
        candidate = render(use_source_markers);
        bool changed;
        do {
            changed = false;
            for (std::size_t i = 0; i < use_source_markers.size(); ++i) {
                if (!use_source_markers[i]) {
                    continue;
                }
                use_source_markers[i] = false;
                auto trial = render(use_source_markers);
                if (preserves_structure(children, trial.bytes)) {
                    candidate = std::move(trial);
                    changed = true;
                } else {
                    use_source_markers[i] = true;
                }
            }
        } while (changed);
    }
    if (!candidate.bytes.empty()) {
        output.write(candidate.bytes);
    }
}

} // namespace blitz_md
