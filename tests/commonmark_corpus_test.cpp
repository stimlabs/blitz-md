#include "commonmark_corpus.hpp"
#include "test_runner.hpp"

#include <stdexcept>
#include <string>
#include <string_view>

using blitz_md::test::corpus;
using blitz_md::test::require;

BLITZ_MD_TEST(commonmark_corpus_endpoints) {
    const auto& first = corpus.get_example(1);
    require(first.number == 1 && first.section == "Tabs", "unexpected first example");
    require(first.markdown == "\tfoo\tbaz\t\tbim\n", "unexpected Markdown");
    require(&first == &corpus.get_example(1), "lookups must reuse stored examples");

    const auto& last = corpus.get_example(652);
    require(last.number == 652 && last.section == "Textual content", "unexpected last example");
    require(last.markdown == "Multiple     spaces\n", "unexpected Markdown");
}

BLITZ_MD_TEST(commonmark_corpus_rejects_out_of_range_numbers) {
    for (int number : {0, 653}) {
        try {
            corpus.get_example(number);
        } catch (const std::runtime_error& error) {
            require(std::string_view(error.what()).find("example " + std::to_string(number) + " ") !=
                        std::string_view::npos,
                    "range error must name the requested example");
            continue;
        }
        require(false, "out-of-range example must fail");
    }
}
