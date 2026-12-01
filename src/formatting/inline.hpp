#pragma once

#include "document.hpp"
#include "formatting/byte_output.hpp"

namespace blitz_md {

void format_inline(std::span<const Inline> children, ByteOutput& output);

} // namespace blitz_md
