#ifndef WEAVE_MARKDOWN_MARKDOWN_H
#define WEAVE_MARKDOWN_MARKDOWN_H

#include <cstddef>
#include <string>
#include <vector>

// The Markdown parser shared by templates and notes. It reads CommonMark
// blocks plus tables, task lists and wikilinks. Every node records the bytes
// of the source it came from, so an edit can replace one node's bytes and
// copy the rest of the file unchanged.

namespace weave {
namespace markdown {

// A range of bytes in the source: [start, end).
struct Range {
    std::size_t start = 0;
    std::size_t end = 0;
};

enum class Kind { DOCUMENT, HEADING, PARAGRAPH, CODE, QUOTE, LIST, ITEM, TABLE, ROW, CELL, RULE };

struct Node {
    Kind kind;
    // The whole block, from its first byte to the end of its last line.
    std::size_t start = 0;
    std::size_t end = 0;

    // The text inside the block: a heading without its `#`, a paragraph, the
    // code of a code block, a table cell. A block inside a quote or a list
    // item has a prefix on every line, so its text is in several pieces, one
    // per line. A block with one piece has `text` only.
    Range text;
    std::vector<Range> pieces;

    int level = 0;        // HEADING: 1 to 6
    int checked = -1;     // ITEM: 0 for `[ ]`, 1 for `[x]`, -1 when it has no checkbox
    bool ordered = false; // LIST
    std::string language; // CODE: the word after the opening fence

    std::vector<Node> children;

    explicit Node(Kind k) : kind(k) {}
};

// Where the YAML at the top of a file is, and where the body starts.
struct Frontmatter {
    bool present = false;
    Range yaml;           // the lines between the two `---` lines
    std::size_t body = 0; // offset of the first byte after the closing `---` line
};

Frontmatter find_frontmatter(const std::string &source);

// Parses source[from, end) into a DOCUMENT node. Offsets are into `source`.
Node parse(const std::string &source, std::size_t from = 0);

// The text of a block with the prefixes of its lines removed.
std::string text_of(const std::string &source, const Node &node);

const char *kind_name(Kind kind);

// Inline content: what a paragraph, a heading or a table cell holds.

enum class InlineKind { TEXT, CODE, EMPHASIS, STRONG, LINK, IMAGE, WIKILINK, AUTOLINK };

struct Inline {
    InlineKind kind;
    Range range;        // the whole element in the parsed text
    std::string text;   // TEXT: the characters a reader sees; CODE: the code
    std::string target; // LINK, IMAGE, WIKILINK, AUTOLINK: the address
    Range target_range; // where the address is written
    std::vector<Inline> children;

    explicit Inline(InlineKind k) : kind(k) {}
};

std::vector<Inline> parse_inline(const std::string &text);

// The text a reader sees: markers, escapes and link addresses removed.
std::string plain_text(const std::string &text);
std::string plain_text(const std::vector<Inline> &inlines);

// Escapes plain text so that it reads back unchanged as Markdown.
std::string escape_text(const std::string &text);

// True if the line would start a block other than a paragraph.
bool starts_block(const std::string &source, Range line);

// Splits source[from, end) into lines, without their line endings.
std::vector<Range> split_lines(const std::string &source, std::size_t from = 0);

} // namespace markdown
} // namespace weave

#endif