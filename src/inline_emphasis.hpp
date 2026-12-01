#pragma once

#include "document.hpp"

#include <vector>

namespace blitz_md::detail {

constexpr unsigned italic = 1;
constexpr unsigned bold = 2;

struct InlinePart {
    const Inline* node;
    std::string path;
    unsigned styles = 0;
    std::vector<InlinePart> children;
};

inline std::vector<InlinePart> merge_emphasis(std::vector<InlinePart> parts);

inline InlinePart wrap_emphasis(InlinePart part, unsigned styles) {
    part.styles = styles;
    // A wrapper covering the entire contents can share the same delimiter run.
    while (part.children.size() == 1 && part.children.front().styles) {
        auto inner = std::move(part.children.front());
        part.styles |= inner.styles;
        part.children = std::move(inner.children);
    }
    return part;
}

inline std::vector<InlinePart> merge_emphasis(std::vector<InlinePart> parts) {
    std::vector<InlinePart> result;
    for (std::size_t start = 0; start < parts.size();) {
        auto& first = parts[start];
        if (!first.styles) {
            result.push_back(std::move(first));
            ++start;
            continue;
        }

        // Keep the longest shared style on the outside of the merged span.
        auto italic_end = start;
        while (italic_end < parts.size() && (parts[italic_end].styles & italic)) {
            ++italic_end;
        }
        auto bold_end = start;
        while (bold_end < parts.size() && (parts[bold_end].styles & bold)) {
            ++bold_end;
        }
        const unsigned shared = italic_end == bold_end ? italic | bold
                              : italic_end > bold_end ? italic : bold;
        const auto end = italic_end > bold_end ? italic_end : bold_end;
        if (end == start + 1) {
            result.push_back(std::move(first));
            start = end;
            continue;
        }

        InlinePart merged{first.node, first.path, shared, {}};
        for (; start < end; ++start) {
            auto& part = parts[start];
            part.styles &= ~shared;
            if (part.styles) {
                merged.children.push_back(std::move(part));
            } else {
                for (auto& child : part.children) {
                    merged.children.push_back(std::move(child));
                }
            }
        }
        merged.children = merge_emphasis(std::move(merged.children));
        result.push_back(wrap_emphasis(std::move(merged), shared));
    }
    return result;
}

inline std::vector<InlinePart> collect_inlines(std::span<const Inline> children,
                                              const std::string& path = {},
                                              unsigned parent = 0) {
    std::vector<InlinePart> parts;
    for (std::size_t index = 0; index < children.size(); ++index) {
        const auto& child = children[index];
        auto location = path.empty() ? std::string{} : path + ".inlines[" + std::to_string(index) + ']';
        unsigned style = 0;
        std::span<const Inline> contents;
        if (const auto* emphasis = std::get_if<Emphasis>(&child)) {
            style = italic;
            contents = emphasis->children;
        } else if (const auto* strong = std::get_if<StrongEmphasis>(&child)) {
            style = bold;
            contents = strong->children;
        }
        if (!style) {
            parts.push_back({&child, std::move(location), 0, {}});
            continue;
        }

        auto inner = collect_inlines(contents, location, style);
        if (style == parent) {
            for (auto& part : inner) {
                parts.push_back(std::move(part));
            }
        } else {
            parts.push_back(wrap_emphasis({&child, std::move(location), style, std::move(inner)},
                                          style));
        }
    }
    return merge_emphasis(std::move(parts));
}

} // namespace blitz_md::detail
