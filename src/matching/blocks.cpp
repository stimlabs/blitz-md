#include "matching/blocks.hpp"
#include "matching/common.hpp"
#include "matching/inline.hpp"

#include <algorithm>
#include <array>
#include <memory>
#include <stdexcept>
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

// Measures leading whitespace of text that starts at column start, with tab
// stops every four columns counted from the start of the source line.
Indent measure_indent(string_view text, std::size_t start = 0) {
    Indent indent;
    std::size_t column = start;
    for (; indent.bytes < text.size(); ++indent.bytes) {
        if (text[indent.bytes] == ' ') {
            ++column;
        } else if (text[indent.bytes] == '\t') {
            column += tab_stop - column % tab_stop;
        } else {
            break;
        }
    }
    indent.columns = column - start;
    return indent;
}

// The unconsumed part of a source line, including its line ending.
struct Cursor {
    string_view full;
    std::size_t column = 0; // Source column of the first byte.

    string_view text() const { return full.substr(0, full.find_first_of("\r\n")); }
};

// Consumes bytes that span columns, such as indentation and a marker.
Cursor advance(Cursor cursor, std::size_t bytes, std::size_t columns) {
    return {cursor.full.substr(bytes), cursor.column + columns};
}

// Consumes up to columns of leading whitespace. When a tab is only partly
// consumed, its remaining columns are written as spaces in the arena.
Cursor strip_columns(Cursor cursor, std::size_t columns,
                     std::pmr::monotonic_buffer_resource& arena) {
    const auto line = cursor.full;
    std::size_t used = 0;
    std::size_t bytes = 0;
    while (bytes < line.size() && used < columns && space_or_tab(line[bytes])) {
        if (line[bytes] == ' ') {
            ++used;
        } else {
            const auto width = tab_stop - (cursor.column + used) % tab_stop;
            if (used + width > columns) {
                const auto spaces = used + width - columns;
                const auto rest = line.substr(bytes + 1);
                auto* data = std::pmr::polymorphic_allocator<char>(&arena)
                                 .allocate(spaces + rest.size());
                std::fill_n(data, spaces, ' ');
                std::ranges::copy(rest, data + spaces);
                return {{data, spaces + rest.size()}, cursor.column + columns};
            }
            used += width;
        }
        ++bytes;
    }
    return {line.substr(bytes), cursor.column + used};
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

struct ListMarker {
    bool ordered = false;
    char symbol = 0; // The bullet character or the ordered delimiter.
    unsigned start = 0;
    std::size_t size = 0; // Bytes of the marker.
};

bool same_list(const ListMarker& a, const ListMarker& b) {
    return a.ordered == b.ordered && a.symbol == b.symbol;
}

// Matches the list marker at the start of rest. Only a nonempty bullet item or
// an ordered item starting at 1 can interrupt a paragraph.
std::optional<ListMarker> list_marker(string_view rest, bool interrupts_paragraph) {
    constexpr std::size_t max_digits = 9;
    ListMarker marker;
    if (rest.starts_with('-') || rest.starts_with('+') || rest.starts_with('*')) {
        marker.symbol = rest.front();
        marker.size = 1;
    } else {
        const auto digits = std::min(rest.size(), rest.find_first_not_of("0123456789"));
        if (digits == 0 || digits > max_digits || digits == rest.size() ||
            (rest[digits] != '.' && rest[digits] != ')')) {
            return std::nullopt;
        }
        marker.ordered = true;
        marker.symbol = rest[digits];
        marker.size = digits + 1;
        for (const char digit : rest.substr(0, digits)) {
            marker.start = marker.start * 10 + static_cast<unsigned>(digit - '0');
        }
        if (interrupts_paragraph && marker.start != 1) {
            return std::nullopt;
        }
    }
    const auto after = rest.substr(marker.size);
    if (!after.empty() && !space_or_tab(after.front())) {
        return std::nullopt;
    }
    if (interrupts_paragraph && blank(after)) {
        return std::nullopt;
    }
    return marker;
}

// Returns the label as written between the brackets of the link reference
// definition at the start of source.
string_view definition_label(string_view source) {
    const auto end = label_end(source);
    return end ? source.substr(1, *end - 2) : string_view{};
}

// A table cell's content and the table syntax and spacing before it.
struct CellSource {
    string_view before;
    string_view content;
};

struct RowSource {
    std::vector<CellSource> cells; // Empty if the line is not a table row.
    string_view after;             // Source after the final cell's content.
};

bool escaped_at(string_view text, std::size_t pos) {
    return pos > 0 && text[pos - 1] == '\\';
}

// Splits a table row, after its leading whitespace, into cells at the pipes
// that no backslash escapes. A leading and a trailing pipe enclose the cells,
// so a line of a single pipe has no cells.
RowSource split_row(string_view line) {
    const auto text = line.substr(std::min(line.size(), line.find_first_not_of(" \t")));
    const auto body = trim(text); // Starts where text starts.
    const std::size_t start = body.starts_with('|') ? 1 : 0;
    if (body.size() == start) {
        return {};
    }
    auto stop = body.size();
    if (body.back() == '|' && !escaped_at(body, stop - 1)) {
        --stop;
    }
    RowSource row;
    std::size_t previous = 0; // End of the previous cell's content.
    std::size_t cell_start = start;
    for (std::size_t pos = start; pos <= stop; ++pos) {
        if (pos < stop && (body[pos] != '|' || escaped_at(body, pos))) {
            continue;
        }
        const auto cell = body.substr(cell_start, pos - cell_start);
        const auto content = trim(cell);
        // Spacing in an empty cell belongs before its position at the next pipe.
        const auto content_start =
            content.empty() ? pos : cell_start + cell.find_first_not_of(" \t");
        row.cells.push_back({body.substr(previous, content_start - previous),
                             body.substr(content_start, content.size())});
        previous = content_start + content.size();
        cell_start = pos + 1;
    }
    row.after = text.substr(previous);
    return row;
}

// A delimiter row cell holds hyphens with an optional colon on either side.
bool delimiter_cell(const CellSource& cell) {
    auto content = cell.content;
    if (content.starts_with(':')) {
        content.remove_prefix(1);
    }
    if (content.ends_with(':')) {
        content.remove_suffix(1);
    }
    return !content.empty() && content.find_first_not_of('-') == string_view::npos;
}

enum class Kind {
    document, blockquote, list, item, paragraph, heading, thematic_break,
    fenced_code, indented_code, html, definition, table
};

// An open or closed block while lines are matched. Lines exclude container prefixes.
struct Node {
    Kind kind = Kind::document;
    Node* parent = nullptr;
    std::vector<std::unique_ptr<Node>> children;
    std::vector<string_view> lines; // Each includes its line ending.
    std::size_t first_line = 0;     // Index of the first source line.
    std::size_t last_line = 0;      // Index of the last nonblank source line.
    bool open = true;
    ListMarker marker;              // Lists and items.
    std::size_t content_indent = 0; // Items: columns before the content.
    Fence fence;                    // Fenced code.
    string_view closing;            // Fenced code.
    HtmlKind html = 0;
    unsigned level = 0;             // Headings.
    string_view content;            // Headings.
};

bool can_contain(Kind parent, Kind child) {
    switch (parent) {
    case Kind::document:
    case Kind::blockquote:
    case Kind::item:
        return child != Kind::item;
    case Kind::list:
        return child == Kind::item;
    default:
        return false;
    }
}

string_view without_ending(string_view line) {
    return line.substr(0, line.find_first_of("\r\n"));
}

// The last line of a block excludes its line ending.
std::span<const string_view> block_lines(std::vector<string_view> lines,
                                         std::pmr::monotonic_buffer_resource& arena) {
    if (!lines.empty()) {
        lines.back() = without_ending(lines.back());
    }
    return store(lines, arena);
}

// Joins paragraph lines into inline content without the first line's leading
// whitespace and the last line's ending. Lines that are not adjacent in the
// input, because container prefixes separate them, are copied to the arena.
string_view join_paragraph(std::span<const string_view> lines,
                           std::pmr::monotonic_buffer_resource& arena) {
    auto first = lines.front();
    first.remove_prefix(std::min(first.size(), first.find_first_not_of(" \t")));
    const auto last = without_ending(lines.back());
    if (lines.size() == 1) {
        return without_ending(first);
    }
    bool adjacent = true;
    for (std::size_t index = 1; index < lines.size(); ++index) {
        adjacent = adjacent &&
                   lines[index - 1].data() + lines[index - 1].size() == lines[index].data();
    }
    if (adjacent) {
        return {first.data(), static_cast<std::size_t>(last.data() + last.size() - first.data())};
    }
    std::size_t size = first.size() + last.size();
    for (std::size_t index = 1; index + 1 < lines.size(); ++index) {
        size += lines[index].size();
    }
    auto* data = std::pmr::polymorphic_allocator<char>(&arena).allocate(size);
    auto* out = std::ranges::copy(first, data).out;
    for (std::size_t index = 1; index + 1 < lines.size(); ++index) {
        out = std::ranges::copy(lines[index], out).out;
    }
    std::ranges::copy(last, out);
    return {data, size};
}

// Index of the last source line of a block, for telling whether a blank line
// separates it from the next block.
std::size_t end_line(const Node& node) {
    if (node.children.empty() ||
        (node.kind != Kind::blockquote && node.kind != Kind::list && node.kind != Kind::item)) {
        return node.last_line;
    }
    const auto child = end_line(*node.children.back());
    return node.kind == Kind::blockquote ? std::max(node.last_line, child) : child;
}

bool separated(const Node& block, const Node& next) {
    return end_line(block) + 1 < next.first_line;
}

// A list is loose when a blank line separates two of its items, or two
// blocks directly inside one of its items.
bool tight(const Node& list) {
    const auto& items = list.children;
    for (std::size_t index = 0; index < items.size(); ++index) {
        if (index + 1 < items.size() && separated(*items[index], *items[index + 1])) {
            return false;
        }
        const auto& children = items[index]->children;
        for (std::size_t child = 0; child + 1 < children.size(); ++child) {
            if (separated(*children[child], *children[child + 1])) {
                return false;
            }
        }
    }
    return true;
}

// Matches lines with the CommonMark block algorithm: each line first continues
// the open containers, then may start new blocks, and its rest is added to the
// innermost open block, possibly as a lazy paragraph continuation.
class BlockMatcher {
public:
    BlockMatcher(string_view input, std::pmr::monotonic_buffer_resource& arena)
        : lines_(split_lines(input)), arena_(arena) {}

    std::span<const Block> match() {
        std::vector<Block> blocks;
        std::size_t next = front_matter(blocks);
        for (; next < lines_.size(); ++next) {
            match_line(next);
        }
        while (tip_ != &root_) {
            close(*tip_);
        }
        for (const auto& child : root_.children) {
            blocks.push_back(convert(*child));
        }
        return store(blocks, arena_);
    }

private:
    enum class Continuation { unmatched, matched, line_consumed };

    std::size_t front_matter(std::vector<Block>& blocks) {
        if (lines_.empty() || lines_.front().text != "---") {
            return 0;
        }
        for (std::size_t last = 1; last < lines_.size(); ++last) {
            if (lines_[last].text == "---" || lines_[last].text == "...") {
                std::vector<string_view> lines;
                for (std::size_t index = 0; index <= last; ++index) {
                    lines.push_back(lines_[index].full);
                }
                blocks.emplace_back(FrontMatter{block_lines(std::move(lines), arena_)});
                return last + 1;
            }
        }
        return 0;
    }

    void match_line(std::size_t index) {
        line_ = index;
        Cursor cursor{lines_[index].full, 0};
        Node* container = &root_;
        while (!container->children.empty() && container->children.back()->open) {
            auto& child = *container->children.back();
            const auto result = continue_block(child, cursor);
            if (result == Continuation::line_consumed) {
                return;
            }
            if (result == Continuation::unmatched) {
                break;
            }
            container = &child;
        }
        last_matched_ = container;
        all_closed_ = container == tip_;
        if (start_blocks(container, cursor)) {
            add_text(*container, cursor);
        }
    }

    Continuation continue_block(Node& node, Cursor& cursor) {
        const auto text = cursor.text();
        const auto indent = measure_indent(text, cursor.column);
        const auto rest = text.substr(indent.bytes);
        switch (node.kind) {
        case Kind::blockquote:
            if (indent.columns >= code_indent || !rest.starts_with('>')) {
                return Continuation::unmatched;
            }
            cursor = quote_content(cursor, indent);
            node.last_line = line_;
            return Continuation::matched;
        case Kind::item:
            if (rest.empty()) {
                if (node.children.empty()) {
                    return Continuation::unmatched; // An item starts with at most one blank line.
                }
                cursor = advance(cursor, indent.bytes, indent.columns);
                return Continuation::matched;
            }
            if (indent.columns < node.content_indent) {
                return Continuation::unmatched;
            }
            cursor = strip_columns(cursor, node.content_indent, arena_);
            return Continuation::matched;
        case Kind::list:
            return Continuation::matched;
        case Kind::paragraph:
            return rest.empty() ? Continuation::unmatched : Continuation::matched;
        case Kind::indented_code:
            if (indent.columns >= code_indent) {
                cursor = strip_columns(cursor, code_indent, arena_);
            } else if (rest.empty()) {
                cursor = advance(cursor, indent.bytes, indent.columns);
            } else {
                return Continuation::unmatched;
            }
            return Continuation::matched;
        case Kind::fenced_code:
            if (indent.columns < code_indent && closes_fence(rest, node.fence)) {
                node.closing = rest.substr(0, rest.find_first_not_of(node.fence.opening.front()));
                node.last_line = line_;
                close(node);
                return Continuation::line_consumed;
            }
            cursor = strip_columns(cursor, node.fence.indent, arena_);
            return Continuation::matched;
        case Kind::html:
            return rest.empty() && node.html >= 6 ? Continuation::unmatched
                                                  : Continuation::matched;
        case Kind::table:
            return split_row(text).cells.empty() ? Continuation::unmatched
                                                  : Continuation::matched;
        default:
            return Continuation::unmatched;
        }
    }

    // Consumes the indentation, the '>', and one optional following space.
    Cursor quote_content(Cursor cursor, Indent indent) {
        cursor = advance(cursor, indent.bytes + 1, indent.columns + 1);
        if (!cursor.full.empty() && space_or_tab(cursor.full.front())) {
            cursor = strip_columns(cursor, 1, arena_);
        }
        return cursor;
    }

    // Starts the blocks that begin on the rest of the line and moves container
    // to the innermost one. Returns false if the line is fully consumed.
    bool start_blocks(Node*& container, Cursor& cursor) {
        while (container->kind != Kind::fenced_code && container->kind != Kind::indented_code &&
               container->kind != Kind::html) {
            const auto text = cursor.text();
            const auto indent = measure_indent(text, cursor.column);
            const auto rest = text.substr(indent.bytes);
            if (indent.columns >= code_indent) {
                if (tip_->kind != Kind::paragraph && !rest.empty()) {
                    cursor = strip_columns(cursor, code_indent, arena_);
                    close_unmatched();
                    container = &add(Kind::indented_code);
                }
                return true;
            }
            if (rest.starts_with('>')) {
                cursor = quote_content(cursor, indent);
                close_unmatched();
                container = &add(Kind::blockquote);
                continue;
            }
            if (const auto heading = atx_heading(rest)) {
                close_unmatched();
                auto& node = add(Kind::heading);
                node.level = heading->level;
                node.content = heading->content;
                close(node);
                return false;
            }
            if (const auto fence = opening_fence(rest, indent.columns)) {
                close_unmatched();
                add(Kind::fenced_code).fence = *fence;
                return false;
            }
            const bool in_paragraph = container->kind == Kind::paragraph;
            const bool maybe_lazy = !all_closed_ && tip_->kind == Kind::paragraph;
            if (const auto kind = html_start(rest, in_paragraph || maybe_lazy)) {
                close_unmatched();
                container = &add(Kind::html);
                container->html = kind;
                return true;
            }
            if (in_paragraph) {
                if (const auto level = setext_level(rest)) {
                    extract_definitions(*container);
                    if (!container->lines.empty()) {
                        container->kind = Kind::heading;
                        container->level = level;
                        container->content = join_paragraph(container->lines, arena_);
                        container->last_line = line_;
                        container->open = false;
                        tip_ = container->parent;
                        return false;
                    }
                }
            }
            if (thematic_break(rest)) {
                close_unmatched();
                close(add(Kind::thematic_break));
                return false;
            }
            if (const auto marker = list_marker(rest, in_paragraph)) {
                container = &start_item(*marker, cursor, indent);
                continue;
            }
            if (in_paragraph && start_table(*container, rest, cursor)) {
                return false;
            }
            return true;
        }
        return true;
    }

    // A delimiter row with as many cells as the paragraph's last line turns that
    // line into the table's header row. Earlier lines stay a paragraph.
    bool start_table(Node& paragraph, string_view rest, Cursor cursor) {
        const auto delimiter = split_row(rest);
        if (delimiter.cells.empty() || !std::ranges::all_of(delimiter.cells, delimiter_cell)) {
            return false;
        }
        const auto columns = [](string_view line) {
            return split_row(without_ending(line)).cells.size();
        };
        // Link reference definitions can leave an open paragraph without lines.
        if (paragraph.lines.empty() || columns(paragraph.lines.back()) != delimiter.cells.size()) {
            return false;
        }
        extract_definitions(paragraph);
        if (paragraph.lines.empty() || columns(paragraph.lines.back()) != delimiter.cells.size()) {
            return false;
        }
        const auto header = paragraph.lines.back();
        paragraph.lines.pop_back();
        if (!paragraph.lines.empty()) {
            paragraph.last_line = line_ - 2; // Paragraph lines are consecutive.
        }
        close(paragraph);
        auto& table = add(Kind::table);
        table.first_line = line_ - 1;
        table.lines = {header, cursor.full};
        return true;
    }

    Node& start_item(const ListMarker& marker, Cursor& cursor, Indent indent) {
        constexpr std::size_t max_padding = 4;
        cursor = advance(cursor, indent.bytes + marker.size, indent.columns + marker.size);
        const auto after = cursor.text();
        const auto spaces = measure_indent(after, cursor.column);
        std::size_t padding = marker.size + spaces.columns;
        // Content that starts with indented code, or an empty first line, starts
        // one column after the marker.
        if (spaces.columns > max_padding || spaces.bytes == after.size()) {
            padding = marker.size + 1;
            cursor = strip_columns(cursor, 1, arena_);
        } else {
            cursor = strip_columns(cursor, spaces.columns, arena_);
        }
        close_unmatched();
        if (tip_->kind != Kind::list || !same_list(tip_->marker, marker)) {
            add(Kind::list).marker = marker;
        }
        auto& item = add(Kind::item);
        item.marker = marker;
        item.content_indent = indent.columns + padding;
        return item;
    }

    void add_text(Node& container, Cursor cursor) {
        const bool blank_line = blank(cursor.text());
        if (!all_closed_ && !blank_line && tip_->kind == Kind::paragraph) {
            add_line(*tip_, spaced_indent(*tip_, cursor)); // Lazy continuation.
            return;
        }
        close_unmatched();
        switch (container.kind) {
        case Kind::fenced_code:
            container.lines.push_back(cursor.full);
            container.last_line = line_;
            break;
        case Kind::indented_code:
            add_line(container, cursor);
            break;
        case Kind::html:
            add_line(container,
                     container.lines.empty() ? spaced_indent(container, cursor) : cursor);
            if (container.html <= 5 && html_ends(container.html, cursor.text())) {
                close(container);
            }
            break;
        case Kind::paragraph:
            add_line(container, spaced_indent(container, cursor));
            break;
        case Kind::table:
            add_line(container, cursor);
            break;
        default:
            if (!blank_line) {
                auto& paragraph = add(Kind::paragraph);
                add_line(paragraph, spaced_indent(paragraph, cursor));
            }
        }
    }

    // The formatter's container prefixes can end at other columns than the
    // source's, which would change the width of tabs in the indentation of
    // paragraph and HTML lines inside containers. Those tabs are written as spaces.
    Cursor spaced_indent(const Node& block, Cursor cursor) {
        const auto indent = measure_indent(cursor.text(), cursor.column);
        if (block.parent == &root_ ||
            cursor.full.substr(0, indent.bytes).find('\t') == string_view::npos) {
            return cursor;
        }
        const auto rest = cursor.full.substr(indent.bytes);
        auto* data = std::pmr::polymorphic_allocator<char>(&arena_)
                         .allocate(indent.columns + rest.size());
        std::fill_n(data, indent.columns, ' ');
        std::ranges::copy(rest, data + indent.columns);
        return {{data, indent.columns + rest.size()}, cursor.column};
    }

    void add_line(Node& node, Cursor cursor) {
        node.lines.push_back(cursor.full);
        if (!blank(cursor.text())) {
            node.last_line = line_;
        }
    }

    Node& add(Kind kind) {
        while (!can_contain(tip_->kind, kind)) {
            close(*tip_);
        }
        auto node = std::make_unique<Node>();
        node->kind = kind;
        node->parent = tip_;
        node->first_line = line_;
        node->last_line = line_;
        tip_->children.push_back(std::move(node));
        tip_ = tip_->children.back().get();
        return *tip_;
    }

    void close_unmatched() {
        if (all_closed_) {
            return;
        }
        while (tip_ != last_matched_) {
            close(*tip_);
        }
        all_closed_ = true;
    }

    void close(Node& node) {
        node.open = false;
        tip_ = node.parent;
        if (node.kind == Kind::indented_code) {
            while (blank(without_ending(node.lines.back()))) {
                node.lines.pop_back(); // The first line is never blank.
            }
        } else if (node.kind == Kind::paragraph) {
            extract_definitions(node);
            if (node.lines.empty()) {
                node.parent->children.pop_back(); // Destroys node.
            }
        }
    }

    // Moves the link reference definitions that start the paragraph before it.
    void extract_definitions(Node& paragraph) {
        auto& siblings = paragraph.parent->children;
        std::size_t first = 0;
        while (first < paragraph.lines.size()) {
            const auto lines = std::span(paragraph.lines).subspan(first);
            const auto lead = lines.front().find_first_not_of(" \t");
            if (lines.front()[lead] != '[') {
                break; // Avoids joining lines that cannot start a definition.
            }
            const auto source = join_paragraph(lines, arena_);
            const auto end = definition_end(source);
            if (!end) {
                break;
            }
            // Find the line whose text ends where the definition ends.
            std::size_t last = 0;
            std::size_t text_end = without_ending(lines.front()).size() - lead;
            std::size_t next_line = lines.front().size() - lead;
            while (text_end != *end) {
                ++last;
                text_end = next_line + without_ending(lines[last]).size();
                next_line += lines[last].size();
            }
            labels_.add(definition_label(source));
            auto definition = std::make_unique<Node>();
            definition->kind = Kind::definition;
            definition->parent = paragraph.parent;
            definition->open = false;
            definition->first_line = paragraph.first_line + first;
            definition->last_line = paragraph.first_line + first + last;
            definition->lines.assign(lines.begin(),
                                     lines.begin() + static_cast<std::ptrdiff_t>(last + 1));
            siblings.insert(siblings.end() - 1, std::move(definition));
            first += last + 1;
        }
        paragraph.lines.erase(paragraph.lines.begin(),
                              paragraph.lines.begin() + static_cast<std::ptrdiff_t>(first));
        paragraph.first_line += first;
    }

    std::span<const Block> convert_children(const Node& node) {
        std::vector<Block> blocks;
        for (const auto& child : node.children) {
            blocks.push_back(convert(*child));
        }
        return store(blocks, arena_);
    }

    Block convert(const Node& node) {
        switch (node.kind) {
        case Kind::blockquote:
            return Blockquote{convert_children(node)};
        case Kind::list: {
            std::vector<ListItem> items;
            for (const auto& item : node.children) {
                items.push_back(ListItem{convert_children(*item)});
            }
            return List{node.marker.ordered ? std::optional(node.marker.start) : std::nullopt,
                        tight(node), store(items, arena_)};
        }
        case Kind::paragraph:
            return Paragraph{inlines(join_paragraph(node.lines, arena_))};
        case Kind::heading:
            return Heading{node.level, inlines(node.content)};
        case Kind::thematic_break:
            return ThematicBreak{};
        case Kind::fenced_code:
            return CodeBlock{store(node.lines, arena_),
                             CodeFence{node.fence.opening, node.fence.info, node.closing}};
        case Kind::indented_code:
            return CodeBlock{block_lines(node.lines, arena_), std::nullopt};
        case Kind::html:
            return HtmlBlock{block_lines(node.lines, arena_)};
        case Kind::definition:
            return LinkReferenceDefinition{block_lines(node.lines, arena_)};
        case Kind::table:
            return convert_table(node);
        default:
            throw std::logic_error("unexpected block kind");
        }
    }

    // Lines hold the header row, the delimiter row, and the body rows.
    Table convert_table(const Node& node) {
        std::vector<TableRow> rows;
        for (std::size_t index = 2; index < node.lines.size(); ++index) {
            rows.push_back(table_row(node.lines[index]));
        }
        const auto delimiter = without_ending(node.lines[1]);
        return Table{table_row(node.lines[0]),
                     delimiter.substr(std::min(delimiter.size(),
                                               delimiter.find_first_not_of(" \t"))),
                     store(rows, arena_)};
    }

    TableRow table_row(string_view line) {
        const auto row = split_row(without_ending(line));
        std::vector<TableCell> cells;
        for (const auto& cell : row.cells) {
            cells.push_back({cell.before, inlines(cell.content)});
        }
        return {store(cells, arena_), row.after};
    }

    std::span<const Inline> inlines(string_view source) {
        return match_inline(source, arena_, labels_);
    }

    std::vector<Line> lines_;
    std::pmr::monotonic_buffer_resource& arena_;
    Node root_;
    Node* tip_ = &root_;          // The innermost open block.
    Node* last_matched_ = &root_; // The innermost block the current line continued.
    bool all_closed_ = true;      // Whether blocks the line did not continue are closed.
    std::size_t line_ = 0;        // Index of the current source line.
    LinkReferenceLabels labels_;
};

void collect_labels(std::span<const Block> blocks, LinkReferenceLabels& labels) {
    for (const auto& block : blocks) {
        if (const auto* definition = std::get_if<LinkReferenceDefinition>(&block)) {
            std::string source;
            for (const auto line : definition->lines) {
                source += line;
            }
            labels.add(definition_label(trim(source)));
        } else if (const auto* quote = std::get_if<Blockquote>(&block)) {
            collect_labels(quote->children, labels);
        } else if (const auto* list = std::get_if<List>(&block)) {
            for (const auto& item : list->items) {
                collect_labels(item.children, labels);
            }
        }
    }
}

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

LinkReferenceLabels link_reference_labels(std::span<const Block> blocks) {
    LinkReferenceLabels labels;
    collect_labels(blocks, labels);
    return labels;
}

} // namespace blitz_md
