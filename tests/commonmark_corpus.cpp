#include "commonmark_corpus.hpp"
#include "test_runner.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace blitz_md::test {
namespace {

constexpr int example_count = 652;

struct Entry {
    CommonMarkExample example;
    std::size_t requests{};
};

using Entries = std::array<Entry, example_count>;

class CorpusReader {
public:
    explicit CorpusReader(std::string_view input) : input_(input) {}

    Entries read() {
        Entries entries{};
        expect('[');
        do {
            auto example = read_example();
            if (example.number < 1 || example.number > example_count) {
                fail("example number out of range");
            }
            auto& entry = entries[example.number - 1];
            if (entry.example.number != 0) {
                fail("duplicate example number");
            }
            entry.example = std::move(example);
        } while (consume(','));
        expect(']');
        skip_whitespace();
        if (position_ != input_.size()) {
            fail("unexpected data after array");
        }
        if (std::ranges::any_of(entries, [](const Entry& entry) {
                return entry.example.number == 0;
            })) {
            fail("missing example numbers");
        }
        return entries;
    }

private:
    CommonMarkExample read_example() {
        CommonMarkExample example;
        bool has_markdown = false;
        expect('{');
        do {
            const auto key = read_string();
            expect(':');
            if (key == "example") {
                example.number = read_integer();
            } else if (key == "section") {
                example.section = read_string();
            } else if (key == "markdown") {
                example.markdown = read_string();
                has_markdown = true;
            } else {
                skip_whitespace();
                if (position_ < input_.size() && input_[position_] == '"') {
                    read_string();
                } else {
                    read_integer();
                }
            }
        } while (consume(','));
        expect('}');
        if (example.section.empty() || !has_markdown) {
            fail("missing section or Markdown");
        }
        return example;
    }

    std::string read_string() {
        expect('"');
        std::string value;
        while (position_ < input_.size()) {
            const char character = input_[position_++];
            if (character == '"') {
                return value;
            }
            if (character == '\\') {
                value += read_escape();
            } else {
                if (static_cast<unsigned char>(character) < 0x20) {
                    fail("unescaped control character");
                }
                value += character;
            }
        }
        fail("unterminated string");
    }

    char read_escape() {
        if (position_ == input_.size()) {
            fail("unterminated escape");
        }
        switch (input_[position_++]) {
        case '"': return '"';
        case '\\': return '\\';
        case 'n': return '\n';
        case 't': return '\t';
        default: fail("unsupported escape");
        }
    }

    int read_integer() {
        skip_whitespace();
        const char* first = input_.data() + position_;
        int value{};
        const auto [end, error] = std::from_chars(first, input_.data() + input_.size(), value);
        if (error != std::errc{}) {
            fail("expected an integer");
        }
        const char* digits = *first == '-' ? first + 1 : first;
        if (*digits == '0' && end - digits > 1) {
            fail("leading zero in integer");
        }
        position_ += end - first;
        return value;
    }

    void skip_whitespace() {
        while (position_ < input_.size() &&
               std::string_view(" \t\r\n").find(input_[position_]) != std::string_view::npos) {
            ++position_;
        }
    }

    bool consume(char character) {
        skip_whitespace();
        if (position_ == input_.size() || input_[position_] != character) {
            return false;
        }
        ++position_;
        return true;
    }

    void expect(char character) {
        if (!consume(character)) {
            fail(std::string("expected '") + character + "'");
        }
    }

    [[noreturn]] void fail(std::string_view message) const {
        throw std::runtime_error(std::string(BLITZ_MD_CORPUS_PATH) + " at byte " +
                                 std::to_string(position_ + 1) + ": " + std::string(message));
    }

    std::string_view input_;
    std::size_t position_{};
};

Entries& load_entries() {
    static auto result = []() -> std::variant<Entries, std::string> {
        try {
            std::ifstream file(BLITZ_MD_CORPUS_PATH, std::ios::binary);
            if (!file) {
                throw std::runtime_error("cannot open " BLITZ_MD_CORPUS_PATH);
            }
            std::ostringstream contents;
            contents << file.rdbuf();
            if (!contents || file.bad()) {
                throw std::runtime_error("cannot read " BLITZ_MD_CORPUS_PATH);
            }
            return CorpusReader(contents.str()).read();
        } catch (const std::runtime_error& error) {
            return std::string(error.what());
        }
    }();
    if (const auto* error = std::get_if<std::string>(&result)) {
        throw std::runtime_error(*error);
    }
    return std::get<Entries>(result);
}

void report_end_of_run() {
    try {
        corpus.report_coverage(std::cout);
    } catch (const std::runtime_error& error) {
        std::cerr << "CommonMark coverage unavailable: " << error.what() << '\n';
    }
}

struct CoverageHook {
    CoverageHook() { set_end_of_run_hook(report_end_of_run); }
};

const CoverageHook coverage_hook;

} // namespace

const CommonMarkExample& CommonMarkCorpus::get_example(int number) const {
    if (number < 1 || number > example_count) {
        throw std::runtime_error("CommonMark example " + std::to_string(number) + " is out of range");
    }
    auto& entry = load_entries()[number - 1];
    ++entry.requests;
    add_failure_context("CommonMark example " + std::to_string(number) +
                        " (" + entry.example.section + ")");
    return entry.example;
}

void CommonMarkCorpus::report_coverage(std::ostream& output) const {
    struct Section {
        std::string_view name;
        std::size_t total{};
        std::vector<int> uncovered;
    };

    const auto& entries = load_entries();
    std::vector<Section> sections;
    for (const auto& entry : entries) {
        auto section = std::ranges::find(sections, entry.example.section, &Section::name);
        if (section == sections.end()) {
            sections.push_back({entry.example.section, 0, {}});
            section = sections.end() - 1;
        }
        ++section->total;
        if (entry.requests == 0) {
            section->uncovered.push_back(entry.example.number);
        }
    }

    output << "CommonMark 0.31.2 example coverage\n";
    for (const auto& section : sections) {
        output << section.name << ": " << section.total - section.uncovered.size()
               << '/' << section.total << " covered\n  Uncovered:";
        if (section.uncovered.empty()) {
            output << " none";
        }
        for (int number : section.uncovered) {
            output << ' ' << number;
        }
        output << '\n';
    }

    output << "Repeated requests:\n";
    bool repeated = false;
    for (const auto& entry : entries) {
        if (entry.requests > 1) {
            output << "  Example " << entry.example.number << ": " << entry.requests << '\n';
            repeated = true;
        }
    }
    if (!repeated) {
        output << "  none\n";
    }
}

} // namespace blitz_md::test
