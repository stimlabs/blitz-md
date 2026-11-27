#pragma once

#include <ostream>
#include <string>

namespace blitz_md::test {

struct CommonMarkExample {
    int number{};
    std::string section;
    std::string markdown;
};

class CommonMarkCorpus {
public:
    const CommonMarkExample& get_example(int number) const;
    void report_coverage(std::ostream& output) const;
};

inline constexpr CommonMarkCorpus corpus;

} // namespace blitz_md::test
