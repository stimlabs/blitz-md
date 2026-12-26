#pragma once

#include <functional>
#include <iosfwd>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace blitz_md {

class ByteOutput;

// Writes the formatted input to the output, or returns an error message for
// input that cannot be formatted.
using Formatter = std::function<std::optional<std::string>(std::string_view, ByteOutput&)>;

// Arguments exclude the executable name.
int run_cli(std::span<const char* const> arguments, std::ostream& output,
            std::ostream& errors, const Formatter& format);

} // namespace blitz_md
