#pragma once

#include <string_view>

namespace blitz_md::test {

using Function = void (*)();

struct Registration {
    Registration(std::string_view name, Function function);
};

void require(bool condition, std::string_view message);

// Include context when the current test fails.
void add_failure_context(std::string_view context);

// Install the optional hook before the test run. The runner calls it even if tests fail.
void set_end_of_run_hook(Function hook);

} // namespace blitz_md::test

#define BLITZ_MD_TEST(name)                                             \
    static void name();                                                 \
    static const ::blitz_md::test::Registration name##_test{#name, name};\
    static void name()
