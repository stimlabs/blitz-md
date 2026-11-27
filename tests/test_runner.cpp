#include "test_runner.hpp"

#include <algorithm>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace blitz_md::test {
namespace {

struct Test {
    std::string name;
    Function function;
};

std::vector<Test>& registered_tests() {
    static std::vector<Test> tests;
    return tests;
}

Function end_of_run_hook = nullptr;
std::vector<std::string> failure_context;

bool run(std::string_view name, Function function) {
    failure_context.clear();
    try {
        function();
        return true;
    } catch (const std::exception& error) {
        std::cerr << name << ": " << error.what() << '\n';
    } catch (...) {
        std::cerr << name << ": unknown exception\n";
    }
    for (const auto& context : failure_context) {
        std::cerr << "  " << context << '\n';
    }
    return false;
}

} // namespace

Registration::Registration(std::string_view name, Function function) {
    registered_tests().push_back({std::string(name), function});
}

void require(bool condition, std::string_view message) {
    if (!condition) {
        throw std::runtime_error(std::string(message));
    }
}

void add_failure_context(std::string_view context) {
    if (std::ranges::find(failure_context, context) == failure_context.end()) {
        failure_context.emplace_back(context);
    }
}

void set_end_of_run_hook(Function hook) {
    end_of_run_hook = hook;
}

} // namespace blitz_md::test

int main() {
    using namespace blitz_md::test;

    int result = EXIT_SUCCESS;
    for (const auto& test : registered_tests()) {
        if (!run(test.name, test.function)) {
            result = EXIT_FAILURE;
        }
    }

    if (end_of_run_hook && !run("end-of-run hook", end_of_run_hook)) {
        result = EXIT_FAILURE;
    }

    return result;
}
