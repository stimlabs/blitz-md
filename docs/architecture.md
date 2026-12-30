# Blitz-MD architecture

## Source layout

- `src/main.cpp` forwards arguments and streams to the CLI.
- `src/cli.cpp` parses arguments, checks or rewrites each file, reports results, and determines the exit code.
- `src/files.cpp` discovers Markdown files, skipping exclusions, and handles reads and writes.
- `src/glob.cpp` matches a glob pattern against a string without accessing the filesystem. `--exclude` uses it.
- `src/format.cpp` matches and formats one document. The executable passes it to the CLI as the formatter.
- `src/matching/` contains the matching module, with block matching in `blocks.cpp` and inline matching in `inline.cpp`.
- `src/formatting/` contains the block formatter in `blocks.cpp`, the inline formatter in `inline.cpp`, and the byte output interface.
- `src/document.hpp` defines the document model shared by the matcher and formatter.
- `tests/` contains the test runner, the CommonMark corpus loader, and the tests.
- `tools/generate_case_folding.py` generates the Unicode case folding table that link label matching uses.

Each module except `main.cpp` declares its interface in a `.hpp` header next to its source file.

## Processing and dependencies

Once a file is read, matching and formatting run entirely in memory with no filesystem dependencies.

Blitz-MD is written in C++20 and built with CMake, and its tests run through CTest. The formatter and its tests use only the C++ standard library. The tests therefore include their own small test runner and a minimal JSON reader for the corpus.

## Matching and formatting

The matcher identifies Markdown structure and captures the content needed to format it. The formatter applies the formatting rules to those findings and emits canonical Markdown through one byte output interface. That interface also writes the open containers' prefixes, `> ` and list indentation, before the first byte of each line. Blockquotes and list items push their prefix when they open and pop it when they close, and a list item's first line gets its marker instead of the indentation. Blank lines get the prefixes without trailing whitespace, such as a bare `>`. Every line therefore gets its prefix, including lines after a hard break or after a line ending inside a code span.

- `--check` compares emitted bytes with the input as they are produced, without buffering the output. At the first mismatch, the output reports through `stopped()` that further bytes no longer matter, and the formatter ends before the next block, list item, or table row. If no mismatch occurs, `--check` looks for leftover input when formatting ends.
- `--write` collects emitted bytes in memory. The file is rewritten only if those bytes differ from the input.

## Matching algorithm

The first implementation uses CommonMark. It also recognizes YAML front matter at the start of the file, and GFM pipe tables so their cells can be formatted while preserving the surrounding table syntax and spacing. Table layout formatting is reserved for a future GFM extension.

The block parser follows the CommonMark parsing strategy and reads one line at a time, tracking the open blocks. Each line first continues the open containers, then may start new blocks, and its rest is added to the innermost open block, possibly as a lazy paragraph continuation. Container prefixes are stripped from the content, keeping the trailing whitespace that marks hard breaks and the leading whitespace of continuation lines. Fenced code is captured as literal text. HTML blocks and link reference definitions are captured as source lines. Each source line of a block keeps its line ending, except the block's last line, so a block at the end of a file without a final line ending compares equal to its formatted form. The matcher skips a leading UTF-8 byte order mark and returns an error for input that contains a NUL byte. Blank lines can mark separate paragraphs within a list item, and the parser preserves those boundaries. It also records whether each list is tight or loose: a list is loose when a blank line separates two of its items, or two blocks directly inside one of its items.

GFM pipe tables start, as in GFM 0.29, when a paragraph line is followed by a delimiter row with the same number of cells, and that line is not read as a setext underline, thematic break, or list item. The paragraph's last line becomes the header row, and its earlier lines stay a paragraph. Each following line with at least one cell is a body row, unless it starts another block, so a table ends at a blank line, at a line of a single pipe, or at the start of another block. Rows are never lazy continuation lines. Cells are split at pipes that no backslash precedes, and a leading and a trailing pipe enclose them. The matcher stores each cell's content, trimmed, for the inline parser, and the table syntax and spacing before it as a source slice, plus the slice after the last cell. Leading whitespace before a row is dropped, as on paragraph lines, because a header row that continued a paragraph could be indented like code. The formatter writes the slices as captured, without trailing whitespace, and escapes the first character of a row without a leading pipe where it would start a list item, because the header row then starts after a blank line instead of continuing a paragraph.

The inline parser runs on paragraph, heading, and table cell content once its block structure is known. It recognizes escapes, entity references, code spans, links, autolinks, and inline HTML, resolves emphasis delimiters, and distinguishes soft and hard line breaks. Line endings inside code spans, link titles, and inline HTML belong to those nodes and are not breaks. It resolves reference links against the link reference definitions collected by the block parser, at any depth and wherever they appear in the document. The block formatter collects the same labels from the document, because escaping emphasis markers matches the formatted inline content again. Together the parsers build the shared document model.

## Document model

`src/document.hpp` defines a `Document` that holds its top-level blocks as an ordered `std::span<const Block>`. Blocks and inline nodes are `std::variant` types with the following payloads. Source bytes are `std::string_view`s into the input.

A `Document` owns the input bytes and a `std::pmr::monotonic_buffer_resource` arena. Child spans are allocated in the arena and source bytes point into the input, so no node owns anything on its own. Everything is released together when the file is done.

| Block                     | Payload                                                                                      |
|---------------------------|----------------------------------------------------------------------------------------------|
| Paragraph                 | Inline children                                                                              |
| Heading                   | Level and inline children                                                                    |
| Thematic break            | None                                                                                         |
| Code block                | Literal code, the info string, and the fences as written, or none for indented code          |
| Blockquote                | Child blocks                                                                                 |
| List                      | Unordered or ordered with a starting number, tight or loose, and items with child blocks     |
| Table                     | Inline children for each cell and source slices for the surrounding table syntax and spacing |
| HTML block                | Source lines without container prefixes                                                      |
| Link reference definition | Source lines without container prefixes                                                      |
| Front matter              | Source lines, including the opening and closing lines                                        |

| Inline node                 | Payload                                                                                     |
|-----------------------------|---------------------------------------------------------------------------------------------|
| Text                        | Source bytes, including backslash escapes and entity references                             |
| Emphasis or strong emphasis | Inline children                                                                             |
| Code span                   | Literal code, including line endings, and the number of backticks in each delimiter        |
| Soft or hard break          | None. Each has its own tag.                                                                 |
| Link or image               | Inline label, target syntax as written, and the label source of collapsed or shortcut links |
| Verbatim inline             | Source bytes of an autolink or inline HTML, for example `<https://example.com>` or `<span>` |

Blockquotes and list items use the same block span type as the document. A one-line list is a list with one item containing one paragraph. Emphasis can hold other inline nodes, including nested emphasis. Child spans allow nesting at any depth while keeping node sizes fixed.

Text keeps source bytes so the formatter copies escapes such as `\_` and entity references such as `&amp;` unchanged. Decoding them would require the formatter to re-escape every character that is special in its output context.

Every line ending in a paragraph's content is followed by the next line's leading whitespace from the source, without container prefixes. This applies at breaks and inside code spans, link titles, and inline HTML. CommonMark treats a line indented four or more spaces inside a paragraph as text. Written without that whitespace, a line such as `    # bar` would start a heading. Inside code spans, link titles, and inline HTML, the whitespace is part of the node's content, so the formatter keeps it as written. After a hard break, the formatter keeps it only where removing it would start a block. A heading ends at its line ending, so the formatter writes each of these line endings in a heading as a space, drops the leading whitespace after a hard break, and keeps it inside code spans, link titles, and inline HTML. The equivalence check compares those line endings in headings as spaces. One known limitation remains: the formatter keeps the label of a collapsed or shortcut reference as written so it names the same definition, so a backslash hard break in such a label in a heading is written as `\ `, for example `# [a\ b]`, which still resolves but shows the backslash.

Tabs count as tab stops every four columns when the matcher measures indentation. When a container prefix or code indentation uses only part of a tab, the matcher stores the remaining columns as spaces, as CommonMark specifies. Inside containers, it also stores the indentation of paragraph lines and of an HTML block's first line as spaces, because the formatter's prefixes can end at other columns than the source's and would change the width of those tabs. All other tabs stay in the content as written. The formatter writes indentation that marks block structure with spaces.

Joining a paragraph's lines, adding container prefixes, and adding a blank line after a link reference definition can move text to the start of a line, where Markdown would read it as block syntax, such as `1.` followed by `a` after a hard break becoming the list item `1. a`. The inline formatter therefore checks the start of each paragraph and each line after a hard break, and escapes the character that would start a list item, thematic break, or heading underline, such as the `.` in `1\. a`. At the start of a paragraph, any list item counts, because no paragraph precedes it there. After a hard break, only blocks that can interrupt a paragraph count, and heading underlines for lazy continuation lines that the formatter writes inside their container. A collapsed or shortcut reference label where such an escape would be needed is written as in the source instead, because the escape would change the label so it no longer names its definition. In headings, it escapes the first `#` of a final run that would read as closing hashes. The equivalence check accepts these added escapes like `\*`. Two known limitations remain, because a backslash would change the content: a paragraph of a single inline HTML tag directly after a link reference definition becomes an HTML block, and a lazy continuation line of only `=` inside a code span, link title, or HTML comment becomes a heading underline.

The formatter derives marker spelling, indentation, blank lines, and the final newline from this structure. It also derives the `<!-- -->` separator between two adjacent lists of the same kind. CommonMark starts a new list when the bullet character or ordered delimiter changes, for example `- a` followed by `+ b`. The formatter writes one marker per kind, so without the separator those lists would merge into one. The formatter also writes its own list indentation, so it puts the separator between a list and a following indented code block, HTML block, or link reference definition whose written indentation reaches the content column of the list's last item, the column after its final marker and one space. Such a block would otherwise become part of that item. A block indented less can't join the item and gets no separator. Because a tab's width depends on where the container prefixes end, a tab counts as four columns, the most it can span. An item whose first block is an indented HTML block or link reference definition starts that block on the line after its marker, because spaces after the marker would become part of the marker. A line holds at most two list markers, so the formatter starts a third nested item's marker on the next line. Otherwise nested empty items such as `- + *` would be written as `- - -`, a thematic break. Ordered numbers stop counting at 999999999 and repeat it, because CommonMark accepts at most nine digits in a marker.
