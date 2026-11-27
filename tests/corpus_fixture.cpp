#include "commonmark_corpus.hpp"
#include "test_runner.hpp"

#include <cstdlib>
#include <filesystem>

BLITZ_MD_TEST(corpus_coverage_fixture) {
    using blitz_md::test::corpus;

    corpus.get_example(1);
    corpus.get_example(1);
    corpus.get_example(652);
}

// The runner executes these tests in registration order.
BLITZ_MD_TEST(corpus_failure_fixture) {
    using blitz_md::test::corpus;
    using blitz_md::test::require;

    if (std::getenv("BLITZ_MD_TEST_CORPUS_FAILURE")) {
        const auto& example = corpus.get_example(2);
        require(std::filesystem::remove(BLITZ_MD_CORPUS_PATH),
                "could not remove the fixture corpus");
        require(&example == &corpus.get_example(2),
                "lookup must work after the corpus file is removed");
        require(false, "intentional corpus assertion failure");
    }
}
