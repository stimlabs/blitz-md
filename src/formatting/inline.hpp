#pragma once

#include "document.hpp"
#include "formatting/byte_output.hpp"
#include "matching/inline.hpp"

namespace blitz_md {

// References must match those the children were matched with.
void format_inline(std::span<const Inline> children, ByteOutput& output,
                   const LinkReferenceLabels& references = {});

// Like format_inline, but writes every line break as a space, as headings need.
void format_inline_on_one_line(std::span<const Inline> children, ByteOutput& output,
                               const LinkReferenceLabels& references = {});

} // namespace blitz_md
