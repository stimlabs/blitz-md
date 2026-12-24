#pragma once

#include <string>
#include <string_view>

namespace blitz_md {

class ByteOutput {
public:
    virtual ~ByteOutput() = default;
    virtual void write(std::string_view bytes) = 0;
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
    void write(std::string_view bytes) override { bytes_.append(bytes); }
    const std::string& bytes() const { return bytes_; }

private:
    std::string bytes_;
};

} // namespace blitz_md
