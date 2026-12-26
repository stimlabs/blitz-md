#pragma once

#include "formatting/byte_output.hpp"

#include <optional>
#include <string>
#include <string_view>

namespace blitz_md {

// Writes the formatted input to output. Returns an error message, writing
// nothing, for input that cannot be formatted.
std::optional<std::string> format_markdown(std::string_view input, ByteOutput& output);

} // namespace blitz_md
