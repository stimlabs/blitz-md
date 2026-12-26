#pragma once

#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace blitz_md {

// Receives formatted bytes and starts each line with the prefixes of the open
// containers, such as "> " for blockquotes and the indentation of list items.
class ByteOutput {
public:
    virtual ~ByteOutput() = default;

    void write(std::string_view bytes) {
        while (!bytes.empty()) {
            if (line_start_) {
                write_prefixes(bytes.front() == '\n');
                line_start_ = false;
            }
            const auto end = bytes.find('\n');
            if (end == std::string_view::npos) {
                write_bytes(bytes);
                return;
            }
            write_bytes(bytes.substr(0, end + 1));
            bytes.remove_prefix(end + 1);
            line_start_ = true;
        }
    }

    // Opens a container whose prefix is first on its first line and rest on later lines.
    void push_prefix(std::string first, std::string rest) {
        prefixes_.push_back({std::move(first), std::move(rest), false});
    }

    void pop_prefix() { prefixes_.pop_back(); }

    // True once further bytes no longer matter, so formatting can end early.
    virtual bool stopped() const { return false; }

protected:
    virtual void write_bytes(std::string_view bytes) = 0;

private:
    struct Prefix {
        std::string first;
        std::string rest;
        bool started = false;
    };

    // Blank lines get the prefixes without trailing whitespace, such as a bare ">".
    void write_prefixes(bool blank_line) {
        std::string prefix;
        for (auto& entry : prefixes_) {
            prefix += entry.started ? entry.rest : entry.first;
            entry.started = true;
        }
        if (blank_line) {
            prefix.erase(prefix.find_last_not_of(' ') + 1);
        }
        if (!prefix.empty()) {
            write_bytes(prefix);
        }
    }

    std::vector<Prefix> prefixes_;
    bool line_start_ = true;
};

// Writes a source line with its CRLF, CR, or LF ending, if any, as LF.
inline void write_line(ByteOutput& output, std::string_view line) {
    const auto content = line.substr(0, line.find_first_of("\r\n"));
    output.write(content);
    if (content.size() < line.size()) {
        output.write("\n");
    }
}

class BufferOutput final : public ByteOutput {
public:
    const std::string& bytes() const { return bytes_; }

protected:
    void write_bytes(std::string_view bytes) override { bytes_.append(bytes); }

private:
    std::string bytes_;
};

// Compares the bytes with the expected ones as they are written, without storing
// them, and stops at the first mismatch.
class CompareOutput final : public ByteOutput {
public:
    // The expected bytes must outlive this object.
    explicit CompareOutput(std::string_view expected) : remaining_(expected) {}

    bool stopped() const override { return mismatch_; }

    // True if exactly the expected bytes were written. Call it after formatting ends.
    bool matches() const { return !mismatch_ && remaining_.empty(); }

protected:
    void write_bytes(std::string_view bytes) override {
        if (mismatch_ || !remaining_.starts_with(bytes)) {
            mismatch_ = true;
            return;
        }
        remaining_.remove_prefix(bytes.size());
    }

private:
    std::string_view remaining_;
    bool mismatch_ = false;
};

} // namespace blitz_md
