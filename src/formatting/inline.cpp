#include "formatting/inline.hpp"

#include <algorithm>
#include <stdexcept>
#include <type_traits>

namespace blitz_md {

void format_inline(std::span<const Inline> children, ByteOutput& output) {
    bool after_soft_break = false;
    for (const auto& child : children) {
        bool strip_leading = after_soft_break;
        after_soft_break = std::holds_alternative<SoftBreak>(child);
        std::visit([&](const auto& node) {
            using T = std::decay_t<decltype(node)>;
            if constexpr (std::is_same_v<T, Text>) {
                auto source = node.source;
                if (strip_leading) {
                    source.remove_prefix(std::min(source.size(), source.find_first_not_of(" \t")));
                    after_soft_break = source.empty();
                }
                if (!source.empty()) {
                    output.write(source);
                }
            } else if constexpr (std::is_same_v<T, SoftBreak>) {
                output.write(" ");
            } else if constexpr (std::is_same_v<T, HardBreak>) {
                if (node.escape_preceding_backslash) {
                    output.write("\\");
                }
                output.write("\\\n");
            } else if constexpr (std::is_same_v<T, CodeSpan>) {
                constexpr std::string_view backticks = "````````````````";
                const auto write_fence = [&] {
                    auto remaining = node.fence_size;
                    while (remaining > 0) {
                        const auto count = std::min(remaining, backticks.size());
                        output.write(backticks.substr(0, count));
                        remaining -= count;
                    }
                };
                write_fence();
                for (const auto line : node.literal) {
                    output.write(line);
                }
                write_fence();
            } else if constexpr (std::is_same_v<T, VerbatimInline>) {
                for (const auto line : node.source) {
                    output.write(line);
                }
            } else {
                throw std::logic_error("unsupported inline node");
            }
        }, child);
    }
}

} // namespace blitz_md
