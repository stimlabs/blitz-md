#include "test_runner.hpp"

#include <stdexcept>
#include <string_view>

BLITZ_MD_TEST(require_reports_failed_condition) {
    using blitz_md::test::require;

    require(true, "a true condition must pass");

    try {
        require(false, "example failure");
    } catch (const std::runtime_error& error) {
        if (std::string_view(error.what()) != "example failure") {
            throw std::runtime_error("require must preserve the failure message");
        }
        return;
    }

    throw std::runtime_error("a false condition must throw");
}
