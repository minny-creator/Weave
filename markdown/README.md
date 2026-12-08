# Markdown Parser

## 1. Overview

The Markdown parser converts Markdown source text into a structured tree of nodes.

It is shared by:
- Markdown note parsing.
- Template parsing, where transformed template text is passed to the same Markdown parser.

The parser identifies Markdown elements and represents them using `Node` objects with corresponding `NodeKind` values.

## 2. Recognised Node Kinds

The following node kinds are currently recognised by the parser:

| Node Kind | Description |
|---|---|
| `DOCUMENT` | Root node representing the complete Markdown document. |
| `FRONTMATTER` | YAML frontmatter at the beginning of a document. |
| `HEADING` | Markdown heading. |
| `PARAGRAPH` | Paragraph containing Markdown content. |
| `FENCED_CODE` | Fenced code block enclosed by backticks or tildes. |
| `INLINE_CODE` | Inline code span enclosed by backticks. |
| `BOLD` | Bold-formatted text. |
| `ITALIC` | Italic-formatted text. |
| `PLACEHOLDER` | Placeholder expression represented as a node by the parser. |
| `AUTOLINK` | Automatically recognised URL or email link. |
| `LINK` | Markdown link. |
| `WIKILINK` | Wikilink-style reference. |
| `LINK_DESTINATION` | Destination or address portion of a Markdown link. |
| `LIST` | Markdown list. |
| `LIST_ITEM` | Individual item within a list. |
| `TABLE` | Markdown table. |
| `TABLE_ROW` | Row within a table. |
| `TABLE_CELL` | Individual cell within a table row. |
| `BLOCKQUOTE` | Block quotation. |
| `THEMATIC_BREAK` | Horizontal thematic separator. |
| `RAW_TEXT` | Plain text content without a more specific formatting node. |

## 3. Node Representation

Each parsed Markdown element is represented by a `Node`.

Nodes maintain source positions and can contain child nodes, allowing the parser to represent nested Markdown structures.

The resulting tree preserves the relationship between document elements and their contents.

## 4. Parsing Responsibilities

The Markdown parser is responsible for:

- Recognising supported Markdown block elements.
- Recognising supported inline formatting.
- Identifying links, link destinations, and wikilinks.
- Identifying code spans and fenced code blocks.
- Constructing the Markdown node tree.
- Preserving source ranges for parsed elements.
- Reporting Markdown parsing errors.

## 5. Usage in Template Parsing

The Markdown parser is also used internally by the Template parser.

The Template parser first replaces `${...}` expressions with placeholder markers. It then passes the transformed text to the Markdown parser.

This allows template holes to be recognised in their Markdown contexts without implementing a separate Markdown parser.

For example:

| Template Input | Markdown Context |
|---|---|
| `<${link}>` | Autolink |
| `` `${command}` `` | Inline code |
| `Hello ${name}!` | Ordinary inline text |
| `[Website](<${link}>)` | Link destination |

The Markdown parser only identifies the structure of the transformed text. Determining the type and position of each template hole is the responsibility of the Template parser.

## 6. Parsing Result

The Markdown parser returns a `markdown::ParseResult`, containing the parsed document tree and parsing diagnostics.

The Template parser uses this result through its `markdown_tree` field.

---

**Note:** The node kinds listed above describe the currently recognised parser elements. They should not be interpreted as a claim of complete CommonMark compliance.