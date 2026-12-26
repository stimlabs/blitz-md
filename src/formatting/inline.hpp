#pragma once

#include "document.hpp"
#include "formatting/byte_output.hpp"
#include "matching/inline.hpp"

namespace blitz_md {

// Writes a paragraph's inline content, escaping text at the start of the
// paragraph or of a line after a hard break that would start a block.
// References must match those the children were matched with.
void format_inline(std::span<const Inline> children, ByteOutput& output,
                   const LinkReferenceLabels& references = {});

// Like format_inline, but writes every line break as a space and escapes hashes
// that would close the heading instead of text that would start a block.
void format_inline_on_one_line(std::span<const Inline> children, ByteOutput& output,
                               const LinkReferenceLabels& references = {});

} // namespace blitz_md
