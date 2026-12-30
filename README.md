# Blitz-MD ⚡️

A fast, opinionated Markdown formatter.

100% vibed by our agents, in C++.

## Commands

- `blitz-md --check [PATH ...] [--exclude VALUE ...]` reports files that need formatting.
- `blitz-md --write [PATH ...] [--exclude VALUE ...]` formats changed files in place.

Pass exactly one of `--check` and `--write`. Pass files or directories as literal paths, and put `--` before paths that start with `-`. With no paths, Blitz-MD starts in the current directory (`.`).

- Blitz-MD processes only `*.md` files, whether passed directly or found by recursively scanning directories, including files covered by ignore files. It ignores all other files.
- It follows symlinks, and `--write` writes to the symlink's target. Each file is processed once, even when several paths lead to it, such as a file and a symlink to it. A directory that a symlink leads back to isn't scanned again.
- It processes files in lexicographic order of their paths.
- If a path doesn't exist, Blitz-MD reports it and exits before processing any file. An error on one file is reported, and the remaining files are still processed.
- A file that contains a NUL byte is an error and is left unchanged.

### Excluding files

Add `--exclude` after the input paths to skip files and directories. It takes one or more values, separated by spaces:

```sh
blitz-md --check . --exclude .venv node_modules "my folder"
blitz-md --write docs --exclude docs/generated "build-*"
```

- `--exclude` needs at least one input path before it, and no input path may follow it, so `blitz-md --write --exclude node_modules docs` is an error. `--` can't follow it either.
- Quote values that contain spaces and glob patterns, so the shell passes them on unchanged.

A value is a literal or a glob pattern. In a pattern, `*` matches any characters except `/`, and `**` matches any characters including `/`. A `**` between two slashes can also match no directory at all, so `docs/**/generated` matches both `docs/generated` and `docs/api/v1/generated`. Every other character matches only itself, including `?`, `[`, and `{`.

Whether a value contains a slash determines what it is matched against:

| Value                              | Matches                                                                                                             |
|------------------------------------|---------------------------------------------------------------------------------------------------------------------|
| `node_modules`, `"build-*"`        | Every file or directory with a matching name, at any depth                                                          |
| `./node_modules`, `docs/generated` | The path relative to the directory where Blitz-MD was invoked, as for input paths, not relative to the scanned path |
| `/home/user/project/docs`          | The absolute path                                                                                                   |

- A name or name pattern never matches the directory where Blitz-MD was invoked or any of its parents, so `--exclude "build-*"` still processes a project in `/home/user/build-1/project`. It matches every other directory, including in input paths outside the invocation directory.
- Blitz-MD doesn't scan excluded directories.
- `--exclude` takes priority over input paths, so `blitz-md --check node_modules/a.md --exclude node_modules` processes nothing.
- An excluded path that doesn't exist matches nothing and is silently ignored.
- A symlink is skipped if it or its target matches. Excluding a symlink by path also excludes its target, and a path pattern such as `link/*.md` also matches inside the symlink's target.

### Output

- `--check` prints each file that needs formatting to stdout, one path per line.
- `--write` prints each file it rewrote to stdout, one path per line.
- Errors go to stderr as `<path>: <message>`.
- Files that are already formatted produce no output.

### Exit codes

| Code | Meaning                                                               |
|------|-----------------------------------------------------------------------|
| `0`  | All checked files are formatted, or `--write` completed successfully. |
| `1`  | An error occurred. This takes precedence over any other exit code.    |
| `2`  | `--check` found at least one file that needs formatting.              |

## Installation

Prebuilt, statically linked binaries for Linux are available on the [releases page](https://github.com/stimlabs/blitz-md/releases). Run all steps in the same shell, because they share the variables from step 1.

1. Choose the version, the platform (`linux-x86_64` or `linux-aarch64`), and the directory to install to:

   ```sh
   VERSION=0.1
   PLATFORM=linux-x86_64
   DESTINATION=$HOME/.local/bin
   ```

2. Download the binary:

   ```sh
   curl -fLo blitz-md "https://github.com/stimlabs/blitz-md/releases/download/release-v${VERSION}/blitz-md-${PLATFORM}"
   ```

3. Install it. Omit `sudo` if you can write to the destination without it, such as `$HOME/.local/bin`:

   ```sh
   install -D -m 755 blitz-md "${DESTINATION}/blitz-md"
   ```

4. If the destination isn't in your `PATH`, add it, then log in again:

   ```sh
   echo "export PATH=\"${DESTINATION}:\$PATH\"" >> ~/.profile
   ```

## Formatting Rules

- Use LF (`\n`) line endings and remove a leading UTF-8 byte order mark.
- Start the file without blank lines, separate consecutive blocks with exactly one blank line except within tight lists, and end each nonempty file with exactly one newline. A file containing only whitespace becomes empty.
- Strip trailing whitespace outside code blocks, HTML blocks, code spans, link and image targets, and inline HTML. Write hard line breaks with a trailing backslash.
- Keep tabs in content as written. Write indentation that marks block structure, such as container prefixes, the indentation of indented code, and the indentation of paragraph and HTML lines inside containers, with spaces.
- Copy YAML front matter as written. Front matter starts when the first line is exactly `---` and ends with the next line that is exactly `---` or `...`. Without a closing line, the file is formatted as plain Markdown.
- Copy HTML blocks, inline HTML, autolinks, link reference definitions, backslash escapes, and entity references as written.
- Format link and image labels like other inline content, and copy their targets, such as `(/url "title")` or `[ref]`, as written. Copy a collapsed or shortcut reference's label as written when formatting it would change which definition it names, as in `[_foo_]`.
- Keep each paragraph on one line, LaTeX-style. Preserve hard line breaks and line endings inside code spans, link titles, and inline HTML. After a line ending inside a code span, link title, or inline HTML, keep the next line's leading whitespace as written. After a hard break, keep it only where removing it would start a block, for example a line indented as `    # text` that would otherwise become a heading.
- Use `#` headings, including for headings originally written with underlines. Put one space after the opening hashes, omit closing hashes, and separate headings from surrounding content with blank lines. Write each heading on one line, replacing any line breaks inside it with a space.
- Use `***` for thematic breaks and separate them from surrounding content with blank lines. Unlike `---`, it can't be read as a heading underline when no blank line separates it from a paragraph, as in a tight list item.
- Always write italics as `*text*` and bold as `**text**`. Merge italics directly inside italics into one level, so `_*text*_` becomes `*text*`, because `**text**` would read as bold. Merge adjacent italics the same way, so `*a*_b_` becomes `*ab*`, because `*a**b*` would read as one italic span containing a literal `**`. Merge bold directly inside or next to bold likewise. Write bold around italics as `***text***`, so `**_text_**` becomes `***text***`. Escape any literal character with a backslash wherever Markdown would otherwise interpret it as formatting or block syntax: an asterisk as `\*`, the marker character of text that joined lines, an added container prefix, or an added blank line would turn into a list item, thematic break, or heading underline, as in `foo\` followed by `1\. a`, and the first `#` of a run that would close a heading, as in `# Learn C \#`.
- Use `-` for unordered lists and `.` after ordered list numbers. Keep each ordered list’s starting number and count up from there, up to 999999999, the largest number CommonMark accepts, which then repeats. Align continuation lines and nested blocks with the first character of the parent item’s text. Keep each list tight or loose as CommonMark defines it, and give each list one style. A tight list has no blank lines between its items or between blocks within an item, even around headings, thematic breaks, and the `<!-- -->` separator. A loose list has one blank line between every pair of consecutive items, even where the source had none. Preserve block boundaries within each item, including blank lines that separate paragraphs. Separate two adjacent unordered lists, or two adjacent ordered lists, with a `<!-- -->` line so they stay separate lists. Put the same line between a list and a following indented code block, HTML block, or link reference definition when its indentation would otherwise make it part of the list’s last item. When an item starts with an indented HTML block or link reference definition, write the marker on its own line and the block on the next line, because spaces after the marker would become part of the marker. Write at most two list markers on one line, and start a third nested item on the next line, so nested empty items such as `- + *` don’t become `- - -`, a thematic break.
- Start each blockquote line with `> ` and use a bare `>` for blank lines within the quote.
- Keep code blocks as written. Indented code stays indented. Fenced code keeps its fences, whether backticks or tildes, and its info string, the text after the opening fence such as `python title="app.py"`. When a fenced code block is still open at the end of the file, add a closing fence that matches the opening fence.
- Apply inline formatting to pipe table cell contents. Preserve the surrounding table syntax and spacing, including escaped pipes such as `\|`, except whitespace at the start and end of each row. Tables start and end as GFM defines them, and can appear inside lists and blockquotes. A header row that followed paragraph text starts after a blank line, and its first character is escaped where it would otherwise start a list item, as in `2\) a | b`.

*Future extensions (GFM)*:

- Pad table cells with spaces so column separators line up vertically.

## References

- [CommonMark Spec](https://spec.commonmark.org/0.31.2/) (version 0.31.2)
- [GitHub Flavored Markdown Spec](https://github.github.com/gfm/) (version 0.29)
