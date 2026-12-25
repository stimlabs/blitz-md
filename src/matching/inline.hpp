#pragma once

#include "document.hpp"

#include <initializer_list>
#include <string>
#include <unordered_set>

namespace blitz_md {

// Matches labels as CommonMark does: full Unicode case folding, with runs of spaces, tabs, and
// line endings collapsed to one space and trimmed. Invalid UTF-8 bytes are kept unchanged.
std::string normalize_link_label(std::string_view label);

// Labels of the link reference definitions that reference links resolve against.
class LinkReferenceLabels {
public:
    LinkReferenceLabels() = default;
    LinkReferenceLabels(std::initializer_list<std::string_view> labels);

    // Takes the label as written between the definition's brackets.
    void add(std::string_view label);
    bool contains(std::string_view label) const;

private:
    std::unordered_set<std::string> normalized_;
};

// Content excludes block prefixes and the block's terminating line ending.
// The returned nodes live in arena and borrow their source bytes from content.
std::span<const Inline> match_inline(std::string_view content,
                                     std::pmr::monotonic_buffer_resource& arena,
                                     const LinkReferenceLabels& references = {});

} // namespace blitz_md
