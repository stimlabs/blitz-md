#include "format.hpp"
#include "formatting/blocks.hpp"
#include "matching/blocks.hpp"

namespace blitz_md {

std::optional<std::string> format_markdown(std::string_view input, ByteOutput& output) {
    Document document{std::string(input)};
    if (auto error = match_blocks(document)) {
        return error;
    }
    format_document(document, output);
    return std::nullopt;
}

} // namespace blitz_md
