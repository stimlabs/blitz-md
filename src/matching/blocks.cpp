#include "matching/blocks.hpp"
#include "matching/common.hpp"
#include "matching/inline.hpp"

#include <algorithm>
#include <array>
#include <vector>

namespace blitz_md {
namespace {

using std::string_view;

constexpr std::size_t code_indent = 4;
constexpr std::size_t tab_stop = 4;

struct Line {
    string_view text; // Excludes the line ending.
    string_view full; // Includes the line ending.
};

std::vector<Line> split_lines(string_view input) {
    std::vector<Line> lines;
    while (!input.empty()) {
        const auto end = std::min(input.size(), input.find_first_of("\r\n"));
        const auto size = end + line_ending_size(input.substr(end));
        lines.push_back({input.substr(0, end), input.substr(0, size)});
        input.remove_prefix(size);
    }
    return lines;
}

bool space_or_tab(char byte) {
    return byte == ' ' || byte == '\t';
}

bool blank(string_view text) {
    return std::ranges::all_of(text, space_or_tab);
}

string_view trim(string_view text) {
    while (!text.empty() && space_or_tab(text.front())) {
        text.remove_prefix(1);
    }
    while (!text.empty() && space_or_tab(text.back())) {
        text.remove_suffix(1);
    }
    return text;
}

bool alpha(char byte) {
    return (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z');
}

char lower(char byte) {
    return byte >= 'A' && byte <= 'Z' ? static_cast<char>(byte - 'A' + 'a') : byte;
}

bool equal_ignoring_case(string_view a, string_view b) {
    return a.size() == b.size() &&
           std::ranges::equal(a, b, [](char x, char y) { return lower(x) == lower(y); });
}

bool contains_ignoring_case(string_view text, string_view needle) {
    return std::ranges::search(text, needle, [](char x, char y) {
        return lower(x) == lower(y);
    }).begin() != text.end();
}

struct Indent {
    std::size_t columns = 0;
    std::size_t bytes = 0;
};

Indent measure_indent(string_view text) {
    Indent indent;
    for (; indent.bytes < text.size(); ++indent.bytes) {
        if (text[indent.bytes] == ' ') {
            ++indent.columns;
        } else if (text[indent.bytes] == '\t') {
            indent.columns += tab_stop - indent.columns % tab_stop;
        } else {
            break;
        }
    }
    return indent;
}

// Removes up to columns of indentation. When the last removed tab is only
// partly used, its remaining columns are written as spaces in the arena.
string_view strip_indent(string_view line, std::size_t columns,
                         std::pmr::monotonic_buffer_resource& arena) {
    std::size_t column = 0;
    std::size_t bytes = 0;
    while (bytes < line.size() && column < columns && space_or_tab(line[bytes])) {
        if (line[bytes] == ' ') {
            ++column;
        } else {
            const auto next = column + tab_stop - column % tab_stop;
            if (next > columns) {
                const auto spaces = next - columns;
                const auto rest = line.substr(bytes + 1);
                auto* data = std::pmr::polymorphic_allocator<char>(&arena)
                                 .allocate(spaces + rest.size());
                std::fill_n(data, spaces, ' ');
                std::ranges::copy(rest, data + spaces);
                return {data, spaces + rest.size()};
            }
            column = next;
        }
        ++bytes;
    }
    return line.substr(bytes);
}

bool thematic_break(string_view rest) {
    if (rest.empty() || string_view("*-_").find(rest.front()) == string_view::npos) {
        return false;
    }
    const char marker = rest.front();
    std::size_t count = 0;
    for (const char byte : rest) {
        if (byte == marker) {
            ++count;
        } else if (!space_or_tab(byte)) {
            return false;
        }
    }
    return count >= 3;
}

unsigned setext_level(string_view rest) {
    rest = trim(rest);
    if (rest.empty() || (rest.front() != '=' && rest.front() != '-') ||
        rest.find_first_not_of(rest.front()) != string_view::npos) {
        return 0;
    }
    return rest.front() == '=' ? 1 : 2;
}

struct AtxHeading {
    unsigned level = 0;
    string_view content;
};

std::optional<AtxHeading> atx_heading(string_view rest) {
    const auto level = std::min(rest.size(), rest.find_first_not_of('#'));
    if (level == 0 || level > 6) {
        return std::nullopt;
    }
    auto after = rest.substr(level);
    if (!after.empty() && !space_or_tab(after.front())) {
        return std::nullopt;
    }
    auto content = trim(after);
    const auto last = content.find_last_not_of('#');
    if (last == string_view::npos) {
        content = {};
    } else if (last + 1 < content.size() && space_or_tab(content[last])) {
        content = trim(content.substr(0, last));
    }
    return AtxHeading{static_cast<unsigned>(level), content};
}

struct Fence {
    std::size_t indent = 0;
    string_view opening;
    string_view info;
};

std::optional<Fence> opening_fence(string_view rest, std::size_t indent) {
    if (!rest.starts_with("```") && !rest.starts_with("~~~")) {
        return std::nullopt;
    }
    const auto size = std::min(rest.size(), rest.find_first_not_of(rest.front()));
    const auto info = rest.substr(size);
    if (rest.front() == '`' && info.find('`') != string_view::npos) {
        return std::nullopt;
    }
    return Fence{indent, rest.substr(0, size), info};
}

bool closes_fence(string_view rest, const Fence& fence) {
    const auto size = std::min(rest.size(), rest.find_first_not_of(fence.opening.front()));
    return size >= fence.opening.size() && blank(rest.substr(size));
}

// Kinds 1 to 7 follow the CommonMark HTML block start conditions.
using HtmlKind = int;

constexpr std::array<string_view, 4> raw_tags{"pre", "script", "style", "textarea"};

constexpr std::array<string_view, 62> block_tags{
    "address", "article", "aside", "base", "basefont", "blockquote", "body", "caption",
    "center", "col", "colgroup", "dd", "details", "dialog", "dir", "div", "dl", "dt",
    "fieldset", "figcaption", "figure", "footer", "form", "frame", "frameset", "h1", "h2",
    "h3", "h4", "h5", "h6", "head", "header", "hr", "html", "iframe", "legend", "li", "link",
    "main", "menu", "menuitem", "nav", "noframes", "ol", "optgroup", "option", "p", "param",
    "search", "section", "summary", "table", "tbody", "td", "tfoot", "th", "thead", "title",
    "tr", "track", "ul"};

bool named(string_view name, std::span<const string_view> names) {
    return std::ranges::any_of(names, [&](string_view candidate) {
        return equal_ignoring_case(name, candidate);
    });
}

string_view tag_name(string_view after_bracket) {
    const auto size = std::min(after_bracket.size(),
        static_cast<std::size_t>(std::ranges::find_if_not(after_bracket, [](char byte) {
            return alpha(byte) || (byte >= '0' && byte <= '9') || byte == '-';
        }) - after_bracket.begin()));
    return after_bracket.substr(0, size);
}

HtmlKind html_start(string_view rest, bool interrupts_paragraph) {
    if (!rest.starts_with('<')) {
        return 0;
    }
    const auto after = rest.substr(1);
    const auto name = tag_name(after);
    const auto follows = after.substr(name.size());
    if (named(name, raw_tags) &&
        (follows.empty() || space_or_tab(follows.front()) || follows.front() == '>')) {
        return 1;
    }
    if (rest.starts_with("<!--")) {
        return 2;
    }
    if (rest.starts_with("<?")) {
        return 3;
    }
    if (rest.starts_with("<!") && rest.size() > 2 && alpha(rest[2])) {
        return 4;
    }
    if (rest.starts_with("<![CDATA[")) {
        return 5;
    }
    const auto closing = after.starts_with('/');
    const auto block_name = tag_name(after.substr(closing ? 1 : 0));
    const auto block_follows = after.substr((closing ? 1 : 0) + block_name.size());
    if (named(block_name, block_tags) &&
        (block_follows.empty() || space_or_tab(block_follows.front()) ||
         block_follows.starts_with('>') || block_follows.starts_with("/>"))) {
        return 6;
    }
    if (!interrupts_paragraph && !named(block_name, raw_tags)) {
        const auto size = html_tag_size(rest);
        if (size != 0 && blank(rest.substr(size))) {
            return 7;
        }
    }
    return 0;
}

bool html_ends(HtmlKind kind, string_view text) {
    switch (kind) {
    case 1:
        return std::ranges::any_of(raw_tags, [&](string_view tag) {
            return contains_ignoring_case(text, "</" + std::string(tag) + ">");
        });
    case 2:
        return text.find("-->") != string_view::npos;
    case 3:
        return text.find("?>") != string_view::npos;
    case 4:
        return text.find('>') != string_view::npos;
    case 5:
        return text.find("]]>") != string_view::npos;
    default:
        return blank(text);
    }
}

// Skips spaces and tabs, including up to one line ending.
std::size_t skip_whitespace(string_view source, std::size_t pos) {
    while (pos < source.size() && space_or_tab(source[pos])) {
        ++pos;
    }
    if (const auto ending = line_ending_size(source.substr(pos))) {
        pos += ending;
        while (pos < source.size() && space_or_tab(source[pos])) {
            ++pos;
        }
    }
    return pos;
}

bool at_line_end(string_view source, std::size_t pos) {
    return pos == source.size() || line_ending_size(source.substr(pos)) != 0;
}

std::size_t skip_spaces(string_view source, std::size_t pos) {
    while (pos < source.size() && space_or_tab(source[pos])) {
        ++pos;
    }
    return pos;
}

std::optional<std::size_t> label_end(string_view source) {
    constexpr std::size_t max_label = 999;
    bool content = false;
    for (std::size_t pos = 1; pos < source.size() && pos <= max_label + 1; ++pos) {
        const char byte = source[pos];
        if (byte == ']') {
            return content ? std::optional(pos + 1) : std::nullopt;
        }
        if (byte == '[') {
            return std::nullopt;
        }
        if (byte == '\\' && pos + 1 < source.size() && punctuation(source[pos + 1])) {
            ++pos;
        }
        content = content || !(space_or_tab(byte) || byte == '\n' || byte == '\r');
    }
    return std::nullopt;
}

std::optional<std::size_t> destination_end(string_view source, std::size_t pos) {
    if (pos < source.size() && source[pos] == '<') {
        for (++pos; pos < source.size(); ++pos) {
            const char byte = source[pos];
            if (byte == '>') {
                return pos + 1;
            }
            if (byte == '<' || byte == '\n' || byte == '\r') {
                return std::nullopt;
            }
            if (byte == '\\' && pos + 1 < source.size() && punctuation(source[pos + 1])) {
                ++pos;
            }
        }
        return std::nullopt;
    }
    const auto start = pos;
    int depth = 0;
    for (; pos < source.size(); ++pos) {
        const auto byte = static_cast<unsigned char>(source[pos]);
        if (byte <= ' ' || byte == 0x7f) {
            break;
        }
        if (byte == '\\' && pos + 1 < source.size() && punctuation(source[pos + 1])) {
            ++pos;
        } else if (byte == '(') {
            ++depth;
        } else if (byte == ')') {
            if (depth == 0) {
                break;
            }
            --depth;
        }
    }
    if (pos == start || depth != 0) {
        return std::nullopt;
    }
    return pos;
}

std::optional<std::size_t> title_end(string_view source, std::size_t pos) {
    if (pos >= source.size() || string_view("\"'(").find(source[pos]) == string_view::npos) {
        return std::nullopt;
    }
    const char opening = source[pos];
    const char closing = opening == '(' ? ')' : opening;
    for (++pos; pos < source.size(); ++pos) {
        const char byte = source[pos];
        if (byte == closing) {
            return pos + 1;
        }
        if (opening == '(' && byte == '(') {
            return std::nullopt;
        }
        if (byte == '\\' && pos + 1 < source.size() && punctuation(source[pos + 1])) {
            ++pos;
        }
    }
    return std::nullopt;
}

// Returns the offset of the line end where the link reference definition at
// the start of source ends, or nullopt if source does not start with one.
std::optional<std::size_t> definition_end(string_view source) {
    if (!source.starts_with('[')) {
        return std::nullopt;
    }
    const auto label = label_end(source);
    if (!label || *label >= source.size() || source[*label] != ':') {
        return std::nullopt;
    }
    const auto destination = destination_end(source, skip_whitespace(source, *label + 1));
    if (!destination) {
        return std::nullopt;
    }
    const auto title_start = skip_whitespace(source, *destination);
    if (title_start > *destination) {
        if (const auto title = title_end(source, title_start)) {
            const auto end = skip_spaces(source, *title);
            if (at_line_end(source, end)) {
                return end;
            }
        }
    }
    const auto end = skip_spaces(source, *destination);
    return at_line_end(source, end) ? std::optional(end) : std::nullopt;
}

class BlockMatcher {
public:
    BlockMatcher(string_view input, std::pmr::monotonic_buffer_resource& arena)
        : lines_(split_lines(input)), arena_(arena) {}

    std::span<const Block> match() {
        std::size_t next = front_matter();
        while (next < lines_.size()) {
            next = match_block(next);
        }
        return store(blocks_, arena_);
    }

private:
    std::size_t front_matter() {
        if (lines_.empty() || lines_.front().text != "---") {
            return 0;
        }
        for (std::size_t last = 1; last < lines_.size(); ++last) {
            if (lines_[last].text == "---" || lines_[last].text == "...") {
                blocks_.emplace_back(FrontMatter{block_lines(0, last + 1)});
                return last + 1;
            }
        }
        return 0;
    }

    std::size_t match_block(std::size_t first) {
        const auto text = lines_[first].text;
        if (blank(text)) {
            return first + 1;
        }
        const auto indent = measure_indent(text);
        if (indent.columns >= code_indent) {
            return indented_code(first);
        }
        const auto rest = text.substr(indent.bytes);
        if (const auto fence = opening_fence(rest, indent.columns)) {
            return fenced_code(first, *fence);
        }
        if (const auto heading = atx_heading(rest)) {
            blocks_.emplace_back(Heading{heading->level, inlines(heading->content)});
            return first + 1;
        }
        if (const auto kind = html_start(rest, false)) {
            return html_block(first, kind);
        }
        if (thematic_break(rest)) {
            blocks_.emplace_back(ThematicBreak{});
            return first + 1;
        }
        return paragraph(first);
    }

    std::size_t indented_code(std::size_t first) {
        std::size_t end = first + 1;
        for (std::size_t next = end; next < lines_.size(); ++next) {
            const auto text = lines_[next].text;
            if (!blank(text)) {
                if (measure_indent(text).columns < code_indent) {
                    break;
                }
                end = next + 1;
            }
        }
        std::vector<string_view> literal;
        for (std::size_t index = first; index < end; ++index) {
            const auto& line = lines_[index];
            literal.push_back(strip_indent(index + 1 == end ? line.text : line.full,
                                           code_indent, arena_));
        }
        blocks_.emplace_back(CodeBlock{store(literal, arena_), std::nullopt});
        return end;
    }

    std::size_t fenced_code(std::size_t first, const Fence& fence) {
        std::vector<string_view> literal;
        string_view closing;
        std::size_t next = first + 1;
        for (; next < lines_.size(); ++next) {
            const auto text = lines_[next].text;
            const auto indent = measure_indent(text);
            const auto rest = text.substr(indent.bytes);
            if (indent.columns < code_indent && closes_fence(rest, fence)) {
                closing = rest.substr(0, rest.find_first_not_of(fence.opening.front()));
                ++next;
                break;
            }
            literal.push_back(strip_indent(lines_[next].full, fence.indent, arena_));
        }
        blocks_.emplace_back(CodeBlock{store(literal, arena_),
                                       CodeFence{fence.opening, fence.info, closing}});
        return next;
    }

    std::size_t html_block(std::size_t first, HtmlKind kind) {
        std::size_t end = first;
        if (kind <= 5) {
            while (end < lines_.size() && !html_ends(kind, lines_[end].text)) {
                ++end;
            }
            end = std::min(end + 1, lines_.size());
        } else {
            ++end;
            while (end < lines_.size() && !html_ends(kind, lines_[end].text)) {
                ++end;
            }
        }
        blocks_.emplace_back(HtmlBlock{block_lines(first, end)});
        return end;
    }

    bool interrupts_paragraph(string_view rest, std::size_t indent) const {
        return opening_fence(rest, indent) || atx_heading(rest) ||
               html_start(rest, true) != 0 || thematic_break(rest);
    }

    std::size_t paragraph(std::size_t first) {
        std::size_t end = first + 1;
        for (; end < lines_.size(); ++end) {
            const auto text = lines_[end].text;
            if (blank(text)) {
                break;
            }
            const auto indent = measure_indent(text);
            if (indent.columns >= code_indent) {
                continue;
            }
            const auto rest = text.substr(indent.bytes);
            if (const auto level = setext_level(rest)) {
                const auto start = definitions(first, end);
                if (start == end) {
                    return end; // The underline starts a new block.
                }
                blocks_.emplace_back(Heading{level, inlines(content(start, end))});
                return end + 1;
            }
            if (interrupts_paragraph(rest, indent.columns)) {
                break;
            }
        }
        if (const auto start = definitions(first, end); start < end) {
            blocks_.emplace_back(Paragraph{inlines(content(start, end))});
        }
        return end;
    }

    // Adds the link reference definitions that start the paragraph lines
    // [first, end) and returns the first line after them.
    std::size_t definitions(std::size_t first, std::size_t end) {
        while (first < end) {
            const auto source = content(first, end);
            const auto offset = definition_end(source);
            if (!offset) {
                break;
            }
            const auto* stop = source.data() + *offset;
            auto last = first;
            while (lines_[last].text.data() + lines_[last].text.size() != stop) {
                ++last;
            }
            blocks_.emplace_back(LinkReferenceDefinition{block_lines(first, last + 1)});
            first = last + 1;
        }
        return first;
    }

    // Paragraph content from the first line's text to the end of the last line's text.
    string_view content(std::size_t first, std::size_t end) const {
        const auto start = lines_[first].text;
        const auto* begin = start.data() + measure_indent(start).bytes;
        const auto last = lines_[end - 1].text;
        return {begin, static_cast<std::size_t>(last.data() + last.size() - begin)};
    }

    std::span<const string_view> block_lines(std::size_t first, std::size_t end) {
        std::vector<string_view> result;
        for (std::size_t index = first; index < end; ++index) {
            result.push_back(index + 1 == end ? lines_[index].text : lines_[index].full);
        }
        return store(result, arena_);
    }

    std::span<const Inline> inlines(string_view source) {
        return match_inline(source, arena_);
    }

    std::vector<Line> lines_;
    std::pmr::monotonic_buffer_resource& arena_;
    std::vector<Block> blocks_;
};

} // namespace

std::optional<std::string> match_blocks(Document& document) {
    string_view input = document.input;
    if (input.find('\0') != string_view::npos) {
        document.blocks = {};
        return "input contains a NUL byte";
    }
    if (input.starts_with("\xEF\xBB\xBF")) {
        input.remove_prefix(3);
    }
    document.blocks = BlockMatcher(input, document.arena).match();
    return std::nullopt;
}

} // namespace blitz_md
