#pragma once

#include "document.hpp"

namespace blitz_md {

// Content excludes block prefixes and the block's terminating line ending.
// The returned nodes live in arena and borrow their source bytes from content.
std::span<const Inline> match_inline(std::string_view content,
                                     std::pmr::monotonic_buffer_resource& arena);

} // namespace blitz_md
