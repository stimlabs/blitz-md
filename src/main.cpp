#include "cli.hpp"

#include <iostream>

int main(int argc, char* argv[]) {
    const auto arguments = std::span{argv, static_cast<std::size_t>(argc)};
    return blitz_md::run_cli(
        arguments.subspan(arguments.empty() ? 0 : 1), std::cout, std::cerr,
        [](std::string_view input) { return std::string(input); });
}
