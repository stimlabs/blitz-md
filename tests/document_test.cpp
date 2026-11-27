#include "../src/document.hpp"
#include "test_runner.hpp"

#include <memory>
#include <type_traits>

static_assert(!std::is_copy_constructible_v<blitz_md::Document>);
static_assert(!std::is_copy_assignable_v<blitz_md::Document>);
static_assert(!std::is_move_constructible_v<blitz_md::Document>);
static_assert(!std::is_move_assignable_v<blitz_md::Document>);
static_assert(std::is_trivially_destructible_v<blitz_md::Inline>);
static_assert(std::is_trivially_destructible_v<blitz_md::Block>);

namespace {

template<class Node, class... Values>
std::span<const Node> store(blitz_md::Document& document, const Values&... values) {
    auto* nodes = std::pmr::polymorphic_allocator<Node>(&document.arena)
                      .allocate(sizeof...(values));
    std::size_t index = 0;
    (std::construct_at(nodes + index++, values), ...);
    return {nodes, sizeof...(values)};
}

} // namespace

BLITZ_MD_TEST(document_preserves_nested_nodes_and_source_bytes) {
    using namespace blitz_md;
    using blitz_md::test::require;

    Document document("> - An *\\_&amp;*\n");
    const std::string_view input(document.input);
    const auto plain = store<Inline>(document, Text{input.substr(8, 7)});
    const auto paragraph = store<Block>(document, Paragraph{
        store<Inline>(document, Text{input.substr(4, 3)}, Emphasis{plain})});
    const auto items = store<ListItem>(document, ListItem{paragraph});
    const auto list = store<Block>(document, List{std::nullopt, true, items});
    document.blocks = store<Block>(document, Blockquote{list});

    require(document.blocks.size() == 1, "expected one top-level block");
    const auto& quote = std::get<Blockquote>(document.blocks.front());
    require(quote.children.size() == 1, "expected one block in the quote");
    const auto& nested_list = std::get<List>(quote.children.front());
    require(!nested_list.start && nested_list.tight, "expected a tight unordered list");
    require(nested_list.items.size() == 1, "expected one list item");
    const auto& item = nested_list.items.front();
    require(item.children.size() == 1, "expected one block in the list item");
    const auto& nested_paragraph = std::get<Paragraph>(item.children.front());
    require(nested_paragraph.children.size() == 2, "expected text followed by emphasis");
    const auto prefix = std::get<Text>(nested_paragraph.children.front()).source;
    require(prefix == "An " && prefix.data() == input.data() + 4,
            "expected the paragraph text to refer to the input");
    const auto& emphasis = std::get<Emphasis>(nested_paragraph.children.back());
    require(emphasis.children.size() == 1, "expected one emphasized node");
    const auto source = std::get<Text>(emphasis.children.front()).source;
    require(source == "\\_&amp;" && source.data() == input.data() + 8,
            "expected the original escape and entity bytes to refer to the input");
}
