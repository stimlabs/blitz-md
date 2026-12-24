#pragma once

#include "document.hpp"

namespace blitz_md {

// Matches document.input and stores the top-level blocks in document.blocks.
// Returns an error message, leaving no blocks, for input that cannot be matched,
// such as input containing a NUL byte.
std::optional<std::string> match_blocks(Document& document);

} // namespace blitz_md
