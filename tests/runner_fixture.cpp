#include "test_runner.hpp"

#include <iostream>
#include <stdexcept>
#include <string>

namespace {

const blitz_md::test::Registration failing_test{
    std::string("test with a dynamically generated name"),
    [] { blitz_md::test::require(false, "intentional failure"); },
};

const auto mutable_name_test = [] {
    static std::string name = "original mutable name";
    const blitz_md::test::Registration registration{
        name,
        [] { throw std::runtime_error("intentional failure after name mutation"); },
    };
    for (char& character : name) {
        character = 'x';
    }
    return registration;
}();

BLITZ_MD_TEST(runs_after_failure) {
    std::cerr << "test after failure ran\n";
}

void report_end_of_run() {
    std::cerr << "end-of-run hook ran\n";
}

struct HookRegistration {
    HookRegistration() {
        blitz_md::test::set_end_of_run_hook(report_end_of_run);
    }
};

const HookRegistration hook_registration;

} // namespace
