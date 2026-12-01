#pragma once

#include "document.hpp"
#include "formatting/byte_output.hpp"

namespace blitz_md {

// Throws std::logic_error if canonical emphasis changes the inline structure.
void format_inline(std::span<const Inline> children, ByteOutput& output);

} // namespace blitz_md
