#pragma once

#include "document.hpp"
#include "matching/inline.hpp"

namespace blitz_md {

// Matches document.input and stores the top-level blocks in document.blocks.
// Reference links resolve against the link reference definitions at any depth.
// Returns an error message, leaving no blocks, for input that cannot be matched,
// such as input containing a NUL byte.
std::optional<std::string> match_blocks(Document& document);

// Labels of the link reference definitions in blocks, including those nested
// in blockquotes and list items.
LinkReferenceLabels link_reference_labels(std::span<const Block> blocks);

} // namespace blitz_md
