#pragma once

#include <functional>
#include <iosfwd>
#include <span>
#include <string>
#include <string_view>

namespace blitz_md {

using Formatter = std::function<std::string(std::string_view)>;

// Arguments exclude the executable name.
int run_cli(std::span<const char* const> arguments, std::ostream& output,
            std::ostream& errors, const Formatter& format);

} // namespace blitz_md
