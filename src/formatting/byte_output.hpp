#pragma once

#include <string>
#include <string_view>

namespace blitz_md {

class ByteOutput {
public:
    virtual ~ByteOutput() = default;
    virtual void write(std::string_view bytes) = 0;
};

class BufferOutput final : public ByteOutput {
public:
    void write(std::string_view bytes) override { bytes_.append(bytes); }
    const std::string& bytes() const { return bytes_; }

private:
    std::string bytes_;
};

} // namespace blitz_md
