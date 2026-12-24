#pragma once

#include <cstddef>
#include <memory>
#include <memory_resource>
#include <span>
#include <string_view>
#include <type_traits>
#include <vector>

// Helpers shared by the block and inline matchers.
namespace blitz_md {

inline bool punctuation(char byte) {
    return (byte >= '!' && byte <= '/') || (byte >= ':' && byte <= '@') ||
           (byte >= '[' && byte <= '`') || (byte >= '{' && byte <= '~');
}

inline std::size_t line_ending_size(std::string_view source) {
    if (source.starts_with("\r\n")) {
        return 2;
    }
    return source.starts_with('\n') || source.starts_with('\r') ? 1 : 0;
}

// Returns the size of the complete open or closing tag at the start of source, or 0.
std::size_t html_tag_size(std::string_view source);

// Arena spans hold only trivially destructible values.
template<class T>
std::span<const T> store(const std::vector<T>& values,
                         std::pmr::monotonic_buffer_resource& arena) {
    static_assert(std::is_trivially_destructible_v<T>);
    if (values.empty()) {
        return {};
    }
    auto* data = std::pmr::polymorphic_allocator<T>(&arena).allocate(values.size());
    std::uninitialized_copy(values.begin(), values.end(), data);
    return {data, values.size()};
}

} // namespace blitz_md
