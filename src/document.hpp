#pragma once

#include <cstddef>
#include <memory_resource>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

namespace blitz_md {

struct Text;
struct Emphasis;
struct StrongEmphasis;
struct CodeSpan;
struct SoftBreak;
struct HardBreak;
struct Link;
struct Image;
struct VerbatimInline;

using Inline = std::variant<Text, Emphasis, StrongEmphasis, CodeSpan, SoftBreak,
                            HardBreak, Link, Image, VerbatimInline>;

struct Text {
    std::string_view source; // Includes escapes and entity references.
};

struct Emphasis {
    std::span<const Inline> children;
};

struct StrongEmphasis {
    std::span<const Inline> children;
};

// A multiline payload can retain line endings while omitting container prefixes.
struct CodeSpan {
    std::span<const std::string_view> literal;
    std::size_t fence_size = 1;
};

struct SoftBreak {};
struct HardBreak {
    bool escape_preceding_backslash = false; // A space-spelled break follows a literal backslash.
};

struct Link {
    std::span<const Inline> label;
    std::span<const std::string_view> target; // Empty for a shortcut reference.
    // Collapsed and shortcut references name their definition with this label source.
    std::span<const std::string_view> reference_label{};
};

struct Image {
    std::span<const Inline> label;
    std::span<const std::string_view> target; // Empty for a shortcut reference.
    // Collapsed and shortcut references name their definition with this label source.
    std::span<const std::string_view> reference_label{};
};

struct VerbatimInline {
    std::span<const std::string_view> source;
};

struct Paragraph;
struct Heading;
struct ThematicBreak;
struct CodeBlock;
struct Blockquote;
struct List;
struct Table;
struct HtmlBlock;
struct LinkReferenceDefinition;
struct FrontMatter;

using Block = std::variant<Paragraph, Heading, ThematicBreak, CodeBlock, Blockquote,
                           List, Table, HtmlBlock, LinkReferenceDefinition, FrontMatter>;

struct Paragraph {
    std::span<const Inline> children;
};

struct Heading {
    unsigned level = 1;
    std::span<const Inline> children;
};

struct ThematicBreak {};

struct CodeFence {
    std::string_view opening;
    std::string_view info;
    std::string_view closing; // Empty if the source has no closing fence.
};

struct CodeBlock {
    std::span<const std::string_view> literal;
    std::optional<CodeFence> fence; // Absent for indented code.
};

struct Blockquote {
    std::span<const Block> children;
};

struct ListItem {
    std::span<const Block> children;
};

struct List {
    std::optional<unsigned> start; // Absent for unordered lists.
    bool tight = false;
    std::span<const ListItem> items;
};

struct TableCell {
    std::string_view before; // Table syntax and spacing between cell contents.
    std::span<const Inline> children;
};

struct TableRow {
    std::span<const TableCell> cells;
    std::string_view after; // Source after the final cell's content.
};

struct Table {
    TableRow header;
    std::string_view delimiter;
    std::span<const TableRow> rows;
};

struct HtmlBlock {
    std::span<const std::string_view> lines; // Excludes container prefixes.
};

struct LinkReferenceDefinition {
    std::span<const std::string_view> lines; // Excludes container prefixes.
};

struct FrontMatter {
    std::span<const std::string_view> lines; // Includes both delimiters.
};

// Node spans refer to arena storage. Source views refer to input.
struct Document {
    explicit Document(std::string bytes) : input(std::move(bytes)) {}

    Document(const Document&) = delete;
    Document& operator=(const Document&) = delete;
    Document(Document&&) = delete;
    Document& operator=(Document&&) = delete;

    const std::string input;
    std::pmr::monotonic_buffer_resource arena;
    std::span<const Block> blocks;
};

} // namespace blitz_md
