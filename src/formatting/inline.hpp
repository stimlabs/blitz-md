#pragma once

#include "document.hpp"
#include "formatting/byte_output.hpp"
#include "matching/inline.hpp"

namespace blitz_md {

// References must match those the children were matched with.
void format_inline(std::span<const Inline> children, ByteOutput& output,
                   const LinkReferenceLabels& references = {});

} // namespace blitz_md
