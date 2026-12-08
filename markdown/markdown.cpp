#include "markdown/markdown.h"

#include <cctype>

namespace weave {
namespace markdown {

namespace {

const int TAB_WIDTH = 4;
const int CODE_INDENT = 4; // a line indented this far is code, not a new block

bool is_space(char c) {
    return c == ' ' || c == '\t';
}

bool is_blank(const std::string &s, Range line) {
    for (std::size_t i = line.start; i < line.end; ++i)
        if (!is_space(s[i]))
            return false;
    return true;
}

// The first byte of a line that is not indentation, and how many columns the
// indentation is wide.
struct Indent {
    std::size_t at;
    int columns;
};

Indent indent_of(const std::string &s, Range line) {
    Indent in{line.start, 0};
    while (in.at < line.end && is_space(s[in.at])) {
        in.columns += s[in.at] == '\t' ? TAB_WIDTH : 1;
        ++in.at;
    }
    return in;
}

// The line without its first `columns` columns of indentation.
Range without_indent(const std::string &s, Range line, int columns) {
    int seen = 0;
    while (line.start < line.end && is_space(s[line.start]) && seen < columns) {
        seen += s[line.start] == '\t' ? TAB_WIDTH : 1;
        ++line.start;
    }
    return line;
}

Range trimmed(const std::string &s, Range r) {
    while (r.start < r.end && is_space(s[r.start]))
        ++r.start;
    while (r.end > r.start && is_space(s[r.end - 1]))
        --r.end;
    return r;
}

std::size_t run_length(const std::string &s, std::size_t at, std::size_t end, char c) {
    std::size_t n = 0;
    while (at + n < end && s[at + n] == c)
        ++n;
    return n;
}

// "# Title" or "## Title ##". Sets `text` to the title.
int heading_level(const std::string &s, Range line, Range *text) {
    Indent in = indent_of(s, line);
    if (in.columns >= CODE_INDENT)
        return 0;
    std::size_t level = run_length(s, in.at, line.end, '#');
    std::size_t after = in.at + level;
    if (level < 1 || level > 6 || (after < line.end && !is_space(s[after])))
        return 0;
    Range title = trimmed(s, {after, line.end});
    std::size_t closing = title.end;
    while (closing > title.start && s[closing - 1] == '#')
        --closing;
    if (closing == title.start || (closing < title.end && is_space(s[closing - 1])))
        title = trimmed(s, {title.start, closing});
    if (text)
        *text = title;
    return static_cast<int>(level);
}

// "---", "***" or "___", with spaces allowed between the characters.
bool is_rule(const std::string &s, Range line) {
    Indent in = indent_of(s, line);
    if (in.columns >= CODE_INDENT || in.at == line.end)
        return false;
    char mark = s[in.at];
    if (mark != '-' && mark != '*' && mark != '_')
        return false;
    int count = 0;
    for (std::size_t i = in.at; i < line.end; ++i) {
        if (s[i] == mark)
            ++count;
        else if (!is_space(s[i]))
            return false;
    }
    return count >= 3;
}

// The line under a paragraph that turns it into a heading: "===" or "---".
int setext_level(const std::string &s, Range line) {
    Indent in = indent_of(s, line);
    Range rest = trimmed(s, {in.at, line.end});
    if (in.columns >= CODE_INDENT || rest.start == rest.end)
        return 0;
    char mark = s[rest.start];
    if (mark != '=' && mark != '-')
        return 0;
    if (run_length(s, rest.start, rest.end, mark) != rest.end - rest.start)
        return 0;
    return mark == '=' ? 1 : 2;
}

struct Fence {
    char mark;          // ` or ~
    std::size_t length; // how many of them open the block
    int indent;         // columns before the fence, removed from every code line
    Range info;         // the rest of the opening line
};

bool fence_start(const std::string &s, Range line, Fence *fence) {
    Indent in = indent_of(s, line);
    if (in.columns >= CODE_INDENT || in.at == line.end)
        return false;
    char mark = s[in.at];
    if (mark != '`' && mark != '~')
        return false;
    std::size_t length = run_length(s, in.at, line.end, mark);
    if (length < 3)
        return false;
    Range info = trimmed(s, {in.at + length, line.end});
    if (mark == '`' && s.find('`', info.start) < info.end)
        return false;
    if (fence)
        *fence = {mark, length, in.columns, info};
    return true;
}

bool fence_end(const std::string &s, Range line, const Fence &fence) {
    Indent in = indent_of(s, line);
    if (in.columns >= CODE_INDENT)
        return false;
    std::size_t length = run_length(s, in.at, line.end, fence.mark);
    return length >= fence.length && is_blank(s, {in.at + length, line.end});
}

bool quote_start(const std::string &s, Range line, Range *inner) {
    Indent in = indent_of(s, line);
    if (in.columns >= CODE_INDENT || in.at == line.end || s[in.at] != '>')
        return false;
    std::size_t after = in.at + 1;
    if (after < line.end && s[after] == ' ')
        ++after;
    if (inner)
        *inner = {after, line.end};
    return true;
}

struct Marker {
    bool ordered;
    char mark;        // - * + for bullets, . or ) for numbers
    std::size_t at;   // where the marker starts
    Range content;    // the rest of the line after the marker
    int width;        // columns from the start of the line to the content
    bool starts_at_1; // only such a numbered item may interrupt a paragraph
};

bool list_marker(const std::string &s, Range line, Marker *marker) {
    Indent in = indent_of(s, line);
    if (in.columns >= CODE_INDENT || in.at == line.end)
        return false;
    std::size_t at = in.at;
    Marker m{false, s[at], in.at, {}, 0, true};
    if (s[at] == '-' || s[at] == '*' || s[at] == '+') {
        ++at;
    } else {
        std::size_t digits = 0;
        while (at < line.end && std::isdigit(static_cast<unsigned char>(s[at])) && digits < 9) {
            ++at;
            ++digits;
        }
        if (digits == 0 || at == line.end || (s[at] != '.' && s[at] != ')'))
            return false;
        m.ordered = true;
        m.mark = s[at];
        m.starts_at_1 = s.compare(in.at, digits, "1") == 0;
        ++at;
    }
    if (at < line.end && !is_space(s[at]))
        return false;
    // One to four spaces belong to the marker. More than that is indented
    // code inside the item, so only one space is taken.
    Indent gap = indent_of(s, {at, line.end});
    int spaces = gap.columns;
    if (gap.at == line.end || spaces > CODE_INDENT) {
        spaces = 1;
        gap.at = at < line.end ? at + 1 : at;
    }
    m.content = {gap.at, line.end};
    m.width = in.columns + static_cast<int>(at - in.at) + spaces;
    if (marker)
        *marker = m;
    return true;
}

// "| --- | :-: |": the line that makes the line above it a table header.
bool is_table_rule(const std::string &s, Range line) {
    Range row = trimmed(s, line);
    bool dash = false, pipe = false;
    for (std::size_t i = row.start; i < row.end; ++i) {
        char c = s[i];
        if (c == '-')
            dash = true;
        else if (c == '|')
            pipe = true;
        else if (c != ':' && !is_space(c))
            return false;
    }
    return dash && pipe;
}

// Splits a table row at every `|` that has no backslash before it.
std::vector<Range> table_cells(const std::string &s, Range line) {
    Range row = trimmed(s, line);
    if (row.start < row.end && s[row.start] == '|')
        ++row.start;
    if (row.end > row.start && s[row.end - 1] == '|' &&
        (row.end - 1 == row.start || s[row.end - 2] != '\\'))
        --row.end;
    std::vector<Range> cells;
    std::size_t cell = row.start;
    for (std::size_t i = row.start; i <= row.end; ++i) {
        if (i == row.end || (s[i] == '|' && (i == row.start || s[i - 1] != '\\'))) {
            cells.push_back(trimmed(s, {cell, i}));
            cell = i + 1;
        }
    }
    return cells;
}

// True if `next` starts right after the line break that ends `line`.
bool follows(const std::string &s, Range line, Range next) {
    std::size_t at = line.end;
    if (at < s.size() && s[at] == '\r')
        ++at;
    return at < s.size() && s[at] == '\n' && next.start == at + 1;
}

// Records the text of a block that is made of the given lines.
void set_text(const std::string &s, Node &node, const std::vector<Range> &lines) {
    if (lines.empty())
        return;
    node.text = {lines.front().start, lines.back().end};
    for (std::size_t i = 0; i + 1 < lines.size(); ++i) {
        if (!follows(s, lines[i], lines[i + 1])) {
            node.pieces = lines;
            return;
        }
    }
}

class Parser {
public:
    explicit Parser(const std::string &source) : s(source) {}

    // Parses the lines of one container into `out`.
    void blocks(const std::vector<Range> &lines, std::vector<Node> &out) {
        std::size_t i = 0;
        while (i < lines.size()) {
            Range line = lines[i];
            Range title;
            Fence fence;
            if (is_blank(s, line)) {
                ++i;
            } else if (indent_of(s, line).columns >= CODE_INDENT) {
                i = indented_code(lines, i, out);
            } else if (fence_start(s, line, &fence)) {
                i = fenced_code(lines, i, fence, out);
            } else if (int level = heading_level(s, line, &title)) {
                Node heading(Kind::HEADING);
                heading.start = indent_of(s, line).at;
                heading.end = line.end;
                heading.level = level;
                heading.text = title;
                out.push_back(std::move(heading));
                ++i;
            } else if (is_rule(s, line)) {
                Node rule(Kind::RULE);
                rule.start = indent_of(s, line).at;
                rule.end = line.end;
                out.push_back(std::move(rule));
                ++i;
            } else if (quote_start(s, line, nullptr)) {
                i = quote(lines, i, out);
            } else if (list_marker(s, line, nullptr)) {
                i = list(lines, i, out);
            } else if (i + 1 < lines.size() && s.find('|', line.start) < line.end &&
                       is_table_rule(s, lines[i + 1])) {
                i = table(lines, i, out);
            } else {
                i = paragraph(lines, i, out);
            }
        }
    }

private:
    const std::string &s;

    std::size_t indented_code(const std::vector<Range> &lines, std::size_t i,
                              std::vector<Node> &out) {
        Node code(Kind::CODE);
        code.start = lines[i].start;
        std::vector<Range> text;
        std::size_t last = i;
        for (; i < lines.size(); ++i) {
            bool blank = is_blank(s, lines[i]);
            if (!blank && indent_of(s, lines[i]).columns < CODE_INDENT)
                break;
            text.push_back(without_indent(s, lines[i], CODE_INDENT));
            if (!blank)
                last = i;
        }
        // Blank lines after the code are not part of it.
        text.resize(text.size() - (i - 1 - last));
        code.end = lines[last].end;
        set_text(s, code, text);
        out.push_back(std::move(code));
        return last + 1;
    }

    std::size_t fenced_code(const std::vector<Range> &lines, std::size_t i, const Fence &fence,
                            std::vector<Node> &out) {
        Node code(Kind::CODE);
        code.start = indent_of(s, lines[i]).at;
        std::size_t word = fence.info.start;
        while (word < fence.info.end && !is_space(s[word]))
            ++word;
        code.language = s.substr(fence.info.start, word - fence.info.start);

        std::vector<Range> text;
        std::size_t j = i + 1;
        while (j < lines.size() && !fence_end(s, lines[j], fence))
            text.push_back(without_indent(s, lines[j++], fence.indent));
        bool closed = j < lines.size();
        code.end = lines[closed ? j : j - 1].end;
        code.text = {lines[i].end, lines[i].end};
        set_text(s, code, text);
        out.push_back(std::move(code));
        return closed ? j + 1 : j;
    }

    // A line with no prefix still belongs to the container above it when it
    // only continues a paragraph. CommonMark calls this a lazy continuation.
    bool continues_paragraph(const std::vector<Range> &inner, Range line) const {
        if (inner.empty() || is_blank(s, inner.back()) || is_blank(s, line))
            return false;
        Range previous = inner.back();
        if (heading_level(s, previous, nullptr) || is_rule(s, previous) ||
            fence_start(s, previous, nullptr))
            return false;
        return !starts_block(s, line);
    }

    std::size_t quote(const std::vector<Range> &lines, std::size_t i, std::vector<Node> &out) {
        Node node(Kind::QUOTE);
        node.start = indent_of(s, lines[i]).at;
        std::vector<Range> inner;
        for (; i < lines.size(); ++i) {
            Range rest;
            if (quote_start(s, lines[i], &rest))
                inner.push_back(rest);
            else if (continues_paragraph(inner, lines[i]))
                inner.push_back(lines[i]);
            else
                break;
            node.end = lines[i].end;
        }
        blocks(inner, node.children);
        out.push_back(std::move(node));
        return i;
    }

    // Parses one list item starting at line i, and returns the line after it.
    std::size_t item(const std::vector<Range> &lines, std::size_t i, const Marker &marker,
                     std::vector<Node> &out) {
        Node node(Kind::ITEM);
        node.start = marker.at;
        node.end = lines[i].end;

        Range first = marker.content;
        if (first.end - first.start >= 3 && s[first.start] == '[' && s[first.start + 2] == ']' &&
            (first.start + 3 == first.end || is_space(s[first.start + 3]))) {
            char box = s[first.start + 1];
            if (box == ' ' || box == 'x' || box == 'X') {
                node.checked = box == ' ' ? 0 : 1;
                first = trimmed(s, {first.start + 3, first.end});
            }
        }
        node.text = first;

        std::vector<Range> inner{first};
        std::size_t blanks = 0; // blank lines seen that may or may not be inside the item
        for (++i; i < lines.size(); ++i) {
            Range line = lines[i];
            if (is_blank(s, line)) {
                ++blanks;
                continue;
            }
            if (indent_of(s, line).columns >= marker.width)
                line = without_indent(s, line, marker.width);
            else if (blanks > 0 || list_marker(s, line, nullptr) ||
                     !continues_paragraph(inner, line))
                break;
            for (; blanks > 0; --blanks)
                inner.push_back({line.start, line.start});
            inner.push_back(line);
            node.end = lines[i].end;
        }
        blocks(inner, node.children);
        out.push_back(std::move(node));
        return i - blanks;
    }

    std::size_t list(const std::vector<Range> &lines, std::size_t i, std::vector<Node> &out) {
        Node node(Kind::LIST);
        Marker first;
        list_marker(s, lines[i], &first);
        node.start = first.at;
        node.ordered = first.ordered;
        while (i < lines.size()) {
            Marker marker;
            if (is_rule(s, lines[i]) || !list_marker(s, lines[i], &marker) ||
                marker.mark != first.mark)
                break;
            i = item(lines, i, marker, node.children);
            node.end = node.children.back().end;
            while (i < lines.size() && is_blank(s, lines[i]))
                ++i;
        }
        out.push_back(std::move(node));
        return i;
    }

    std::size_t table(const std::vector<Range> &lines, std::size_t i, std::vector<Node> &out) {
        Node node(Kind::TABLE);
        node.start = indent_of(s, lines[i]).at;
        std::size_t row = i;
        for (; row < lines.size(); ++row) {
            if (row == i + 1)
                continue; // the rule under the header
            if (row > i && (is_blank(s, lines[row]) || starts_block(s, lines[row])))
                break;
            Node cells(Kind::ROW);
            cells.start = indent_of(s, lines[row]).at;
            cells.end = lines[row].end;
            for (Range range : table_cells(s, lines[row])) {
                Node cell(Kind::CELL);
                cell.start = range.start;
                cell.end = range.end;
                cell.text = range;
                cells.children.push_back(std::move(cell));
            }
            node.children.push_back(std::move(cells));
        }
        node.end = lines[row - 1].end;
        out.push_back(std::move(node));
        return row;
    }

    std::size_t paragraph(const std::vector<Range> &lines, std::size_t i, std::vector<Node> &out) {
        Node node(Kind::PARAGRAPH);
        node.start = indent_of(s, lines[i]).at;
        std::vector<Range> text{{node.start, lines[i].end}};
        for (++i; i < lines.size() && !is_blank(s, lines[i]); ++i) {
            if (int level = setext_level(s, lines[i])) {
                node.kind = Kind::HEADING;
                node.level = level;
                ++i;
                break;
            }
            if (starts_block(s, lines[i]))
                break;
            text.push_back(lines[i]);
        }
        text.back().end = trimmed(s, text.back()).end;
        node.end = node.kind == Kind::HEADING ? lines[i - 1].end : text.back().end;
        set_text(s, node, text);
        out.push_back(std::move(node));
        return i;
    }
};

} // namespace

bool starts_block(const std::string &source, Range line) {
    Marker marker;
    if (heading_level(source, line, nullptr) || is_rule(source, line) ||
        fence_start(source, line, nullptr) || quote_start(source, line, nullptr))
        return true;
    // An empty item, or a numbered one that does not start at 1, is more
    // likely to be a wrapped sentence than a list.
    return list_marker(source, line, &marker) && marker.content.start < marker.content.end &&
           (!marker.ordered || marker.starts_at_1);
}

std::vector<Range> split_lines(const std::string &source, std::size_t from) {
    std::vector<Range> lines;
    std::size_t start = from;
    while (start < source.size()) {
        std::size_t end = source.find('\n', start);
        std::size_t next = end == std::string::npos ? source.size() : end + 1;
        if (end == std::string::npos)
            end = source.size();
        if (end > start && source[end - 1] == '\r')
            --end;
        lines.push_back({start, end});
        start = next;
    }
    return lines;
}

Frontmatter find_frontmatter(const std::string &source) {
    Frontmatter fm;
    std::vector<Range> lines = split_lines(source);
    auto is = [&](Range line, const char *text) {
        Range t = trimmed(source, line);
        return t.start == line.start && source.compare(t.start, t.end - t.start, text) == 0;
    };
    if (lines.empty() || !is(lines[0], "---"))
        return fm;
    for (std::size_t i = 1; i < lines.size(); ++i) {
        if (!is(lines[i], "---") && !is(lines[i], "..."))
            continue;
        fm.present = true;
        fm.yaml = {lines[1].start, lines[i].start};
        fm.body = i + 1 < lines.size() ? lines[i + 1].start : source.size();
        return fm;
    }
    return fm;
}

Node parse(const std::string &source, std::size_t from) {
    Node document(Kind::DOCUMENT);
    document.start = from;
    document.end = source.size();
    Parser(source).blocks(split_lines(source, from), document.children);
    return document;
}

std::string text_of(const std::string &source, const Node &node) {
    if (node.pieces.empty())
        return source.substr(node.text.start, node.text.end - node.text.start);
    std::string text;
    for (Range piece : node.pieces) {
        if (!text.empty())
            text += '\n';
        text.append(source, piece.start, piece.end - piece.start);
    }
    return text;
}

const char *kind_name(Kind kind) {
    switch (kind) {
    case Kind::DOCUMENT: return "Document";
    case Kind::HEADING: return "Heading";
    case Kind::PARAGRAPH: return "Paragraph";
    case Kind::CODE: return "Code";
    case Kind::QUOTE: return "Quote";
    case Kind::LIST: return "List";
    case Kind::ITEM: return "Item";
    case Kind::TABLE: return "Table";
    case Kind::ROW: return "Row";
    case Kind::CELL: return "Cell";
    case Kind::RULE: return "Rule";
    }
    return "?";
}

} // namespace markdown
} // namespace weave