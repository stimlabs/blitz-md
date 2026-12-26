#include "format.hpp"
#include "test_runner.hpp"

namespace {

using namespace blitz_md;
using blitz_md::test::require;

// Collects everything it receives, but asks to stop once it has seen the marker.
class StoppingOutput final : public ByteOutput {
public:
    explicit StoppingOutput(std::string_view marker) : marker_(marker) {}

    bool stopped() const override { return bytes.find(marker_) != std::string::npos; }

    std::string bytes;

protected:
    void write_bytes(std::string_view written) override { bytes.append(written); }

private:
    std::string_view marker_;
};

} // namespace

BLITZ_MD_TEST(format_compares_bytes_as_they_are_written) {
    CompareOutput equal("> a\n> b\n");
    equal.push_prefix("> ", "> ");
    equal.write("a\nb");
    require(!equal.stopped() && !equal.matches(), "expected bytes should be left over");
    equal.write("\n");
    require(!equal.stopped() && equal.matches(), "equal bytes should match");
    equal.write("c");
    require(equal.stopped() && !equal.matches(), "bytes after the expected ones should not match");

    CompareOutput different("abc");
    different.write("ax");
    require(different.stopped() && !different.matches(), "different bytes should stop the output");
    different.write("abc");
    require(different.stopped() && !different.matches(), "a mismatch should be final");

    const CompareOutput empty("");
    require(!empty.stopped() && empty.matches(), "no bytes should match empty input");
}

BLITZ_MD_TEST(format_ends_early_when_the_output_stops) {
    const struct {
        std::string_view source;
        std::string_view written;
    } cases[]{
        {"stop\n\nb\n\nc\n", "stop\n"},
        {"- a\n- stop\n- c\n\nd\n", "- a\n- stop\n"},
        {"> stop\n>\n> b\n\nc\n", "> stop\n"},
        {"- > stop\n  >\n  > b\n- c\n", "- > stop\n"},
        {"| a |\n| - |\n| stop |\n| c |\n\nd\n", "| a |\n| - |\n| stop |\n"},
    };
    for (const auto& [source, written] : cases) {
        StoppingOutput output("stop");
        require(!format_markdown(source, output), "formatting should succeed");
        require(output.bytes == written, "unexpected bytes before stopping: " + output.bytes);
    }
}

BLITZ_MD_TEST(format_errors_write_nothing) {
    BufferOutput output;
    const auto error = format_markdown(std::string_view("# a\n\0", 5), output);
    require(error == "input contains a NUL byte", "expected the matching error");
    require(output.bytes().empty(), "an error should write nothing");
}
