#pragma once

#include "document.hpp"
#include "formatting/byte_output.hpp"

namespace blitz_md {

// Writes the document's blocks with LF line endings, one blank line between
// blocks, and one final LF. A document without blocks produces no output.
void format_document(const Document& document, ByteOutput& output);

} // namespace blitz_md
