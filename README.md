# Weave
Worked under a compiler project named 'weave' and worked on the markdown and template parsers of it.
* **Role:** System Architect — Markdown block & inline parser, schema template parser/matcher.
* **Key files you committed:**
  * `src/markdown/markdown.h`, `src/markdown/markdown.cpp` (block-level Markdown parser)
  * `src/markdown/inline.cpp` (inline Markdown parser: links, code spans, emphasis, etc.)
  * `src/template/template.h`, `src/template/template.cpp` (schema template compilation & hole extraction)
## Deep Dive Into the Code

### 1. Markdown Parser (`src/markdown/`)
* Parses raw `.md` files into a structured tree of **blocks** and **inlines**, while preserving exact **byte offsets** (`start`, `end`) into the original file.
* **Block-level (`markdown.cpp`):**
  * YAML **frontmatter** (`--- ... ---`) at the top of the note.
  * ATX headings (`#`, `##`, ...), paragraphs, blockquotes (`>`), fenced code blocks (`` ``` ``), bullet & ordered lists (`-`, `*`, `1.`), horizontal rules.
* **Inline-level (`inline.cpp`):**
  * Markdown links `[text](url)`, wiki-links `[[target]]`, inline code `` `code` ``, bold/italic spans.
* **Why preserve byte offsets?**
  * Weave **never re-serialises the whole Markdown file** when editing one part. Because every parsed node remembers its exact byte span in the original string, editing `p.link` only splices those exact bytes — preserving the user's formatting, whitespace, and untouched sections!

### 2. Template Compiler (`src/template/`)
* A Weave `schema` defines a Markdown template containing **holes** like `{{title}}`, `{{link}}`, or optional/repeated sections.
* `src/template/template.cpp` parses the template using the same Markdown parser, identifies every hole, and determines its **kind** (e.g., line text, inline link, block, list, section).
* **How it connects to the Checker & Runtime:**
  * **Checker** queries `template` to know which part names exist on a schema and what types they have (so `p.nonexistent` is a compile-time error!).
  * **Runtime (`matcher.cpp`)** matches a real Markdown note's AST against the compiled template tree to bind each hole to its byte span in the note.
### `src/markdown/markdown.h`
```cpp
enum class Kind { DOCUMENT, HEADING, PARAGRAPH, CODE, QUOTE, LIST, ITEM, TABLE, ROW, CELL, RULE };

struct Node {
    Kind kind;
    std::size_t start = 0, end = 0; // whole block [start, end)
    Range text;                     // inner text (e.g. heading without '#')
    std::vector<Range> pieces;      // multi-line blocks inside quotes/lists (prefix stripped per line)
    int level = 0;                  // HEADING: 1..6
    int checked = -1;               // ITEM: 0 [ ], 1 [x], -1 none
    bool ordered = false;           // LIST
    std::string language;           // CODE fence language
    std::vector<Node> children;
};
```
* **Why `pieces`?** A paragraph inside a blockquote (`> line 1\n> line 2`) has `> ` prefixes on every line. Storing `std::vector<Range> pieces` lets `text_of()` reconstruct the logical text while still knowing the exact original byte ranges for lossless editing.

### `src/template/template.h`
```cpp
enum class Spot {
    BLOCK,   // alone on its line: stands for whole blocks
    LINE,    // in a paragraph, heading, or list item
    CODE,    // inside backticks or a code block
    ADDRESS, // link URL, e.g. <${link}>
    CELL     // inside a table row
};
```
* **Why `Spot` matters:** A hole's `Spot` determines both its default type (when not explicitly declared) and **how values written into it are validated/escaped** (e.g., `Spot::LINE` rejects line breaks — tested by `tests/errors/line-break-in-a-line.weave`; `Spot::ADDRESS` rejects spaces — tested by `tests/errors/space-in-an-address.weave`).
