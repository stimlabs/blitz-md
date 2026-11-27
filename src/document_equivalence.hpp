#pragma once

#include "document.hpp"

namespace blitz_md {

// Returns the first differing path, or nullopt for equivalent documents.
// List separators introduced by formatting are permitted in output.
std::optional<std::string> document_difference(const Document& input, const Document& output);

} // namespace blitz_md
