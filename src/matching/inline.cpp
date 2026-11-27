#include "matching/inline.hpp"
#include "matching/unicode_punctuation.hpp"

#include <algorithm>
#include <list>
#include <memory>
#include <optional>
#include <type_traits>
#include <unordered_map>
#include <vector>

namespace blitz_md {
namespace {

using std::string_view;

constexpr char backtick = '`';

bool alpha(char byte) {
    return (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z');
}

bool alnum(char byte) {
    return alpha(byte) || (byte >= '0' && byte <= '9');
}

bool punctuation(char byte) {
    return (byte >= '!' && byte <= '/') || (byte >= ':' && byte <= '@') ||
           (byte >= '[' && byte <= backtick) || (byte >= '{' && byte <= '~');
}

std::size_t line_ending_size(string_view source) {
    if (source.starts_with("\r\n")) {
        return 2;
    }
    return source.starts_with('\n') || source.starts_with('\r') ? 1 : 0;
}

void skip_horizontal_space(string_view& source) {
    source.remove_prefix(std::min(source.size(), source.find_first_not_of(" \t")));
}

bool skip_tag_space(string_view& source) {
    const auto size = source.size();
    skip_horizontal_space(source);
    if (const auto ending = line_ending_size(source)) {
        source.remove_prefix(ending);
        skip_horizontal_space(source);
    }
    return source.size() != size;
}

bool consume(string_view& source, char byte) {
    if (!source.starts_with(byte)) {
        return false;
    }
    source.remove_prefix(1);
    return true;
}

bool consume_attribute(string_view& source) {
    if (source.empty() || !(alpha(source.front()) || source.starts_with('_') ||
                            source.starts_with(':'))) {
        return false;
    }
    source.remove_prefix(1);
    while (!source.empty() && (alnum(source.front()) ||
           string_view("_.:-").find(source.front()) != string_view::npos)) {
        source.remove_prefix(1);
    }

    auto value = source;
    skip_tag_space(value);
    if (!consume(value, '=')) {
        return true;
    }
    skip_tag_space(value);
    if (value.empty()) {
        return false;
    }
    if (value.starts_with('"') || value.starts_with('\'')) {
        const auto end = value.find(value.front(), 1);
        if (end == string_view::npos) {
            return false;
        }
        source = value.substr(end + 1);
    } else {
        const auto size = std::min(value.size(), value.find_first_of(" \t\r\n\"'=<>`"));
        if (size == 0) {
            return false;
        }
        source = value.substr(size);
    }
    return true;
}

std::size_t tag_size(string_view source) {
    auto tail = source.substr(1);
    const bool closing = consume(tail, '/');
    if (tail.empty() || !alpha(tail.front())) {
        return 0;
    }
    do {
        tail.remove_prefix(1);
    } while (!tail.empty() && (alnum(tail.front()) || tail.starts_with('-')));

    while (true) {
        const bool separated = skip_tag_space(tail);
        if (!closing && consume(tail, '/')) {
            return consume(tail, '>') ? source.size() - tail.size() : 0;
        }
        if (consume(tail, '>')) {
            return source.size() - tail.size();
        }
        if (closing || !separated || !consume_attribute(tail)) {
            return 0;
        }
    }
}

bool email_address(string_view address) {
    const auto at = address.find('@');
    if (at == 0 || at == string_view::npos ||
        address.substr(0, at).find_first_not_of(
            "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789"
            ".!#$%&'*+/=?^_`{|}~-") != string_view::npos) {
        return false;
    }

    auto domain = address.substr(at + 1);
    while (true) {
        const auto dot = domain.find('.');
        const auto label = domain.substr(0, dot);
        if (label.empty() || label.size() > 63 || !alnum(label.front()) ||
            !alnum(label.back()) || !std::ranges::all_of(label, [](char byte) {
                return alnum(byte) || byte == '-';
            })) {
            return false;
        }
        if (dot == string_view::npos) {
            return true;
        }
        domain.remove_prefix(dot + 1);
    }
}

std::size_t autolink_size(string_view source) {
    std::size_t end = 1;
    for (; end < source.size() && source[end] != '>'; ++end) {
        const auto byte = static_cast<unsigned char>(source[end]);
        if (byte <= ' ' || byte == 0x7f || byte == '<') {
            return 0;
        }
    }
    if (end == source.size() || end == 1) {
        return 0;
    }
    const auto content = source.substr(1, end - 1);
    const auto colon = content.find(':');
    if (colon >= 2 && colon <= 32 && alpha(content.front()) &&
        std::ranges::all_of(content.substr(1, colon - 1), [](char byte) {
            return alnum(byte) || byte == '+' || byte == '.' || byte == '-';
        })) {
        return end + 1;
    }
    return email_address(content) ? end + 1 : 0;
}

struct HtmlClosers {
    std::size_t comment = 0;
    std::size_t instruction = 0;
    std::size_t cdata = 0;
    std::size_t declaration = 0;
};

std::size_t delimited_html_size(string_view content, std::size_t start,
                                std::size_t opening_size, string_view closing,
                                std::size_t& next_closer) {
    const auto search_start = start + opening_size;
    // Once a search reaches the end, later openers cannot have a closer either.
    if (next_closer < search_start) {
        next_closer = content.find(closing, search_start);
    }
    return next_closer == string_view::npos ? 0 : next_closer + closing.size() - start;
}

std::size_t verbatim_size(string_view content, std::size_t start, HtmlClosers& closers) {
    const auto source = content.substr(start);
    if (source.starts_with("<!-->")) {
        return 5;
    }
    if (source.starts_with("<!--->")) {
        return 6;
    }
    if (source.starts_with("<!--")) {
        return delimited_html_size(content, start, 4, "-->", closers.comment);
    }
    if (source.starts_with("<?")) {
        return delimited_html_size(content, start, 2, "?>", closers.instruction);
    }
    if (source.starts_with("<![CDATA[")) {
        return delimited_html_size(content, start, 9, "]]>", closers.cdata);
    }
    if (source.starts_with("<!") && source.size() > 2 && alpha(source[2])) {
        return delimited_html_size(content, start, 3, ">", closers.declaration);
    }
    if (const auto size = autolink_size(source)) {
        return size;
    }
    return tag_size(source);
}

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

std::span<const string_view> source_lines(string_view source,
                                          std::pmr::monotonic_buffer_resource& arena) {
    std::vector<string_view> lines;
    while (!source.empty()) {
        const auto end = source.find_first_of("\r\n");
        const auto length = end == string_view::npos ? source.size()
            : end + line_ending_size(source.substr(end));
        lines.push_back(source.substr(0, length));
        source.remove_prefix(length);
    }
    return store(lines, arena);
}

std::size_t tick_run(string_view source) {
    return std::min(source.size(), source.find_first_not_of(backtick));
}

using TickRuns = std::unordered_map<std::size_t, std::vector<std::size_t>>;

TickRuns index_tick_runs(string_view source, std::size_t start) {
    TickRuns runs;
    for (auto pos = source.find(backtick, start); pos != string_view::npos;) {
        const auto size = tick_run(source.substr(pos));
        runs[size].push_back(pos);
        pos = source.find(backtick, pos + size);
    }
    return runs;
}

bool ends_with_unescaped_backslash(string_view source) {
    std::size_t count = 0;
    while (source.ends_with('\\')) {
        source.remove_suffix(1);
        ++count;
    }
    return count % 2 != 0;
}

// Invalid UTF-8 bytes have no special delimiter properties.
char32_t code_point(string_view source) {
    if (source.empty()) {
        return U' ';
    }
    const auto first = static_cast<unsigned char>(source.front());
    if (first < 0x80) {
        return first;
    }
    const std::size_t size = first < 0xc2 ? 0 : first < 0xe0 ? 2 :
                             first < 0xf0 ? 3 : first <= 0xf4 ? 4 : 0;
    if (size == 0 || source.size() < size) {
        return 0xfffd;
    }
    char32_t value = first & (0x7f >> size);
    for (std::size_t i = 1; i < size; ++i) {
        const auto byte = static_cast<unsigned char>(source[i]);
        if ((byte & 0xc0) != 0x80) {
            return 0xfffd;
        }
        value = (value << 6) | (byte & 0x3f);
    }
    if ((size == 3 && value < 0x800) || (size == 4 && value < 0x10000) ||
        (value >= 0xd800 && value <= 0xdfff) || value > 0x10ffff) {
        return 0xfffd;
    }
    return value;
}

char32_t preceding_code_point(string_view source) {
    if (source.empty()) {
        return U' ';
    }
    auto start = source.size() - 1;
    while (start > 0 && source.size() - start < 4 &&
           (static_cast<unsigned char>(source[start]) & 0xc0) == 0x80) {
        --start;
    }
    return code_point(source.substr(start));
}

bool delimiter_space(char32_t value) {
    return value == U' ' || value == U'\t' || value == U'\r' ||
           value == U'\n' || value == U'\f' || value == 0x00a0 ||
           value == 0x1680 || (value >= 0x2000 && value <= 0x200a) ||
           value == 0x202f || value == 0x205f || value == 0x3000;
}

bool delimiter_punctuation(char32_t value) {
    if (value < 0x80) {
        return punctuation(static_cast<char>(value));
    }
    const auto range = std::ranges::lower_bound(detail::unicode_punctuation, value, {},
                                                &detail::CodePointRange::last);
    return range != std::end(detail::unicode_punctuation) && value >= range->first;
}

using InlineList = std::list<Inline>;

struct Delimiter {
    InlineList::iterator text;
    char marker;
    std::size_t original_length;
    std::size_t position;
    bool opens;
    bool closes;
};

Delimiter delimiter_at(InlineList::iterator text, string_view content,
                       std::size_t start, std::size_t size) {
    const auto before = preceding_code_point(content.substr(0, start));
    const auto after = code_point(content.substr(start + size));
    const bool before_space = delimiter_space(before);
    const bool after_space = delimiter_space(after);
    const bool before_punct = delimiter_punctuation(before);
    const bool after_punct = delimiter_punctuation(after);
    const bool left = !after_space && (!after_punct || before_space || before_punct);
    const bool right = !before_space && (!before_punct || after_space || after_punct);
    const auto marker = content[start];
    return {text, marker, size, start, left && (marker == '*' || !right || before_punct),
            right && (marker == '*' || !left || after_punct)};
}

void append_node(std::vector<Inline>& nodes, const Inline& node) {
    if (!nodes.empty()) {
        auto* previous = std::get_if<Text>(&nodes.back());
        const auto* current = std::get_if<Text>(&node);
        if (previous && current &&
            previous->source.data() + previous->source.size() == current->source.data()) {
            previous->source = {previous->source.data(),
                                previous->source.size() + current->source.size()};
            return;
        }
    }
    nodes.push_back(node);
}

void resolve_emphasis(InlineList& nodes, std::list<Delimiter>& delimiters,
                      std::pmr::monotonic_buffer_resource& arena) {
    // A failed search bounds subsequent searches for the same closer class.
    std::size_t opener_floor[2][2][3]{};
    for (auto closer = delimiters.begin(); closer != delimiters.end();) {
        if (!closer->closes) {
            ++closer;
            continue;
        }
        auto& floor = opener_floor[closer->marker == '_'][closer->opens][closer->original_length % 3];
        auto opener = closer;
        bool found = false;
        while (opener != delimiters.begin()) {
            --opener;
            if (opener->position < floor) {
                break;
            }
            const auto open_mod = opener->original_length % 3;
            const auto close_mod = closer->original_length % 3;
            const bool blocked = (closer->opens || opener->closes) &&
                                 open_mod != 0 && (open_mod + close_mod) == 3;
            if (opener->marker == closer->marker && opener->opens && !blocked) {
                found = true;
                break;
            }
        }
        if (!found) {
            floor = closer->position;
            if (!closer->opens) {
                closer = delimiters.erase(closer);
            } else {
                ++closer;
            }
            continue;
        }

        auto& opening = std::get<Text>(*opener->text).source;
        auto& closing = std::get<Text>(*closer->text).source;
        const std::size_t used = opening.size() >= 2 && closing.size() >= 2 ? 2 : 1;
        opening.remove_suffix(used);
        closing.remove_prefix(used);

        const auto first_child = std::next(opener->text);
        std::vector<Inline> children;
        for (auto child = first_child; child != closer->text; ++child) {
            append_node(children, *child);
        }
        const auto span = store(children, arena);
        nodes.erase(first_child, closer->text);
        nodes.insert(closer->text, used == 2 ? Inline{StrongEmphasis{span, opener->marker}}
                                             : Inline{Emphasis{span, opener->marker}});
        delimiters.erase(std::next(opener), closer);
        if (opening.empty()) {
            nodes.erase(opener->text);
            delimiters.erase(opener);
        }
        if (closing.empty()) {
            nodes.erase(closer->text);
            closer = delimiters.erase(closer);
        }
    }
}

} // namespace

std::span<const Inline> match_inline(string_view content,
                                     std::pmr::monotonic_buffer_resource& arena) {
    InlineList nodes;
    std::list<Delimiter> delimiters;
    std::optional<TickRuns> tick_runs;
    HtmlClosers html_closers;
    std::size_t text_start = 0;
    const auto flush_text = [&](std::size_t end) {
        if (end > text_start) {
            nodes.emplace_back(Text{content.substr(text_start, end - text_start)});
        }
    };

    for (std::size_t pos = 0; pos < content.size();) {
        const auto tail = content.substr(pos);
        const auto ending = line_ending_size(tail);
        if (ending != 0) {
            const auto text = content.substr(text_start, pos - text_start);
            const auto end = text.find_last_not_of(" \t");
            const auto length = end == string_view::npos ? 0 : end + 1;
            flush_text(text_start + length);
            if (text.ends_with("  ")) {
                nodes.emplace_back(HardBreak{ends_with_unescaped_backslash(text.substr(0, length))});
            } else {
                nodes.emplace_back(SoftBreak{});
            }
            pos += ending;
            text_start = pos;
        } else if (tail.starts_with('\\') && tail.size() > 1) {
            if (const auto size = line_ending_size(tail.substr(1))) {
                flush_text(pos);
                nodes.emplace_back(HardBreak{});
                pos += 1 + size;
                text_start = pos;
            } else {
                pos += punctuation(tail[1]) ? 2 : 1;
            }
        } else if (tail.starts_with('*') || tail.starts_with('_')) {
            const auto size = std::min(tail.size(), tail.find_first_not_of(tail.front()));
            flush_text(pos);
            nodes.emplace_back(Text{tail.substr(0, size)});
            delimiters.push_back(delimiter_at(std::prev(nodes.end()), content, pos, size));
            pos += size;
            text_start = pos;
        } else if (tail.starts_with(backtick)) {
            const auto size = tick_run(tail);
            const auto literal_start = pos + size;
            if (!tick_runs) {
                tick_runs = index_tick_runs(content, literal_start);
            }
            const auto found = tick_runs->find(size);
            if (found != tick_runs->end()) {
                const auto& positions = found->second;
                const auto close = std::lower_bound(positions.begin(), positions.end(), literal_start);
                if (close != positions.end()) {
                    flush_text(pos);
                    nodes.emplace_back(CodeSpan{
                        source_lines(content.substr(literal_start, *close - literal_start), arena),
                        size});
                    pos = *close + size;
                    text_start = pos;
                    continue;
                }
            }
            pos = literal_start;
        } else if (tail.starts_with('<')) {
            if (const auto size = verbatim_size(content, pos, html_closers)) {
                flush_text(pos);
                nodes.emplace_back(VerbatimInline{source_lines(tail.substr(0, size), arena)});
                pos += size;
                text_start = pos;
            } else {
                ++pos;
            }
        } else {
            ++pos;
        }
    }

    const auto end = content.find_last_not_of(" \t");
    flush_text(end == string_view::npos ? 0 : end + 1);
    resolve_emphasis(nodes, delimiters, arena);
    std::vector<Inline> result;
    for (const auto& node : nodes) {
        append_node(result, node);
    }
    return store(result, arena);
}

} // namespace blitz_md
