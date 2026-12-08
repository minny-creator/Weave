#include "markdown/markdown.h"

#include <cctype>
#include <cstring>

// Inline Markdown: code spans, emphasis, links, wikilinks and autolinks.
// Emphasis follows the CommonMark algorithm: runs of `*` and `_` are first
// kept as delimiters, and a closing run is paired with the nearest opening
// run of the same character.

namespace weave {
namespace markdown {

namespace {

bool is_punctuation(char c) {
    return std::ispunct(static_cast<unsigned char>(c)) != 0;
}

bool is_whitespace(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

// One piece of a line while it is being parsed: either a finished node, or
// a run of `*` or `_` that may still open or close emphasis.
struct Piece {
    Inline node;
    bool delimiter = false;
    char mark = 0;
    int count = 0;    // characters of the run not yet used
    int original = 0; // length of the run as written
    bool opens = false;
    bool closes = false;

    explicit Piece(Inline n) : node(std::move(n)) {}
};

class InlineParser {
public:
    explicit InlineParser(const std::string &text) : s(text) {}

    std::vector<Inline> parse(std::size_t from, std::size_t to) {
        std::vector<Piece> pieces;
        std::size_t i = from;
        while (i < to) {
            char c = s[i];
            if (c == '\\' && i + 1 < to && is_punctuation(s[i + 1])) {
                add_text(pieces, i, i + 2, std::string(1, s[i + 1]));
                i += 2;
            } else if (c == '`') {
                i = code(pieces, i, to);
            } else if (c == '[' && i + 1 < to && s[i + 1] == '[') {
                i = wikilink(pieces, i, to);
            } else if (c == '[' || (c == '!' && i + 1 < to && s[i + 1] == '[')) {
                i = link(pieces, i, to);
            } else if (c == '<') {
                i = autolink(pieces, i, to);
            } else if (c == '*' || c == '_') {
                i = delimiter(pieces, i, from, to);
            } else {
                add_text(pieces, i, i + 1, std::string(1, c));
                ++i;
            }
        }
        return finish(pieces);
    }

private:
    const std::string &s;

    static void add_text(std::vector<Piece> &pieces, std::size_t start, std::size_t end,
                         const std::string &text) {
        if (!pieces.empty() && !pieces.back().delimiter &&
            pieces.back().node.kind == InlineKind::TEXT) {
            pieces.back().node.text += text;
            pieces.back().node.range.end = end;
            return;
        }
        Inline node(InlineKind::TEXT);
        node.range = {start, end};
        node.text = text;
        pieces.emplace_back(std::move(node));
    }

    std::size_t run(std::size_t at, std::size_t to, char c) const {
        std::size_t n = 0;
        while (at + n < to && s[at + n] == c)
            ++n;
        return n;
    }

    // `code`: closed by a run of backticks as long as the opening one.
    std::size_t code(std::vector<Piece> &pieces, std::size_t i, std::size_t to) {
        std::size_t ticks = run(i, to, '`');
        std::size_t close = i + ticks;
        while (close < to) {
            close = s.find('`', close);
            if (close == std::string::npos || close >= to)
                break;
            std::size_t length = run(close, to, '`');
            if (length == ticks) {
                Inline node(InlineKind::CODE);
                node.range = {i, close + ticks};
                node.text = s.substr(i + ticks, close - i - ticks);
                for (char &c : node.text)
                    if (c == '\n')
                        c = ' ';
                // One space on each side is padding: `` `a` `` holds `a`.
                if (node.text.size() > 2 && node.text.front() == ' ' && node.text.back() == ' ' &&
                    node.text.find_first_not_of(' ') != std::string::npos)
                    node.text = node.text.substr(1, node.text.size() - 2);
                pieces.emplace_back(std::move(node));
                return close + ticks;
            }
            close += length;
        }
        add_text(pieces, i, i + ticks, std::string(ticks, '`'));
        return i + ticks;
    }

    // [[target]] or [[target|shown text]]
    std::size_t wikilink(std::vector<Piece> &pieces, std::size_t i, std::size_t to) {
        std::size_t close = s.find("]]", i + 2);
        std::size_t line_end = s.find('\n', i);
        if (close == std::string::npos || close >= to || close > line_end || close == i + 2) {
            add_text(pieces, i, i + 1, "[");
            return i + 1;
        }
        Inline node(InlineKind::WIKILINK);
        node.range = {i, close + 2};
        std::size_t bar = s.find('|', i + 2);
        if (bar >= close)
            bar = close;
        node.target_range = {i + 2, bar};
        node.target = s.substr(i + 2, bar - i - 2);
        if (bar < close) {
            Inline shown(InlineKind::TEXT);
            shown.range = {bar + 1, close};
            shown.text = s.substr(bar + 1, close - bar - 1);
            node.children.push_back(std::move(shown));
        }
        pieces.emplace_back(std::move(node));
        return close + 2;
    }

    // The `]` that closes the `[` at `open`, skipping nested brackets,
    // escapes and code.
    std::size_t closing_bracket(std::size_t open, std::size_t to) const {
        int depth = 0;
        for (std::size_t i = open; i < to; ++i) {
            if (s[i] == '\\') {
                ++i;
            } else if (s[i] == '`') {
                std::size_t ticks = run(i, to, '`');
                std::size_t close = s.find(std::string(ticks, '`'), i + ticks);
                i = close == std::string::npos || close >= to ? i + ticks - 1 : close + ticks - 1;
            } else if (s[i] == '[') {
                ++depth;
            } else if (s[i] == ']' && --depth == 0) {
                return i;
            }
        }
        return std::string::npos;
    }

    // Reads "(address)" or "(address "title")" at `i`. Returns the offset
    // after the `)`, or npos if this is not a link address.
    std::size_t address(std::size_t i, std::size_t to, Range *target) const {
        if (i >= to || s[i] != '(')
            return std::string::npos;
        ++i;
        while (i < to && is_whitespace(s[i]))
            ++i;
        if (i < to && s[i] == '<') {
            std::size_t close = s.find('>', i);
            if (close == std::string::npos || close >= to)
                return std::string::npos;
            *target = {i + 1, close};
            i = close + 1;
        } else {
            std::size_t start = i;
            for (int depth = 0; i < to && !is_whitespace(s[i]); ++i) {
                if (s[i] == '\\')
                    ++i;
                else if (s[i] == '(')
                    ++depth;
                else if (s[i] == ')' && depth-- == 0)
                    break;
            }
            *target = {start, i};
        }
        while (i < to && is_whitespace(s[i]))
            ++i;
        if (i < to && (s[i] == '"' || s[i] == '\'')) {
            std::size_t close = s.find(s[i], i + 1);
            if (close == std::string::npos || close >= to)
                return std::string::npos;
            i = close + 1;
            while (i < to && is_whitespace(s[i]))
                ++i;
        }
        return i < to && s[i] == ')' ? i + 1 : std::string::npos;
    }

    // [text](address) or ![text](address)
    std::size_t link(std::vector<Piece> &pieces, std::size_t i, std::size_t to) {
        bool image = s[i] == '!';
        std::size_t open = image ? i + 1 : i;
        std::size_t close = closing_bracket(open, to);
        Range target;
        std::size_t end = close == std::string::npos ? close : address(close + 1, to, &target);
        if (end == std::string::npos) {
            add_text(pieces, i, i + 1, std::string(1, s[i]));
            return i + 1;
        }
        Inline node(image ? InlineKind::IMAGE : InlineKind::LINK);
        node.range = {i, end};
        node.target_range = target;
        node.target = s.substr(target.start, target.end - target.start);
        node.children = parse(open + 1, close);
        pieces.emplace_back(std::move(node));
        return end;
    }

    // <https://example.com> or <name@example.com>
    std::size_t autolink(std::vector<Piece> &pieces, std::size_t i, std::size_t to) {
        std::size_t close = i + 1;
        bool colon = false, at = false;
        while (close < to && s[close] != '>' && s[close] != '<' && !is_whitespace(s[close])) {
            colon = colon || s[close] == ':';
            at = at || s[close] == '@';
            ++close;
        }
        bool scheme = colon && std::isalpha(static_cast<unsigned char>(s[i + 1]));
        if (close >= to || s[close] != '>' || !(scheme || at) || close == i + 1) {
            add_text(pieces, i, i + 1, "<");
            return i + 1;
        }
        Inline node(InlineKind::AUTOLINK);
        node.range = {i, close + 1};
        node.target_range = {i + 1, close};
        node.target = s.substr(i + 1, close - i - 1);
        pieces.emplace_back(std::move(node));
        return close + 1;
    }

    // A run of `*` or `_`. Whether it can open or close emphasis depends on
    // the characters on either side of it.
    std::size_t delimiter(std::vector<Piece> &pieces, std::size_t i, std::size_t from,
                          std::size_t to) {
        char mark = s[i];
        std::size_t length = run(i, to, mark);
        char before = i > from ? s[i - 1] : ' ';
        char after = i + length < to ? s[i + length] : ' ';
        bool left = !is_whitespace(after) &&
                    (!is_punctuation(after) || is_whitespace(before) || is_punctuation(before));
        bool right = !is_whitespace(before) &&
                     (!is_punctuation(before) || is_whitespace(after) || is_punctuation(after));

        Inline node(InlineKind::TEXT);
        node.range = {i, i + length};
        Piece piece(std::move(node));
        piece.delimiter = true;
        piece.mark = mark;
        piece.count = piece.original = static_cast<int>(length);
        // `_` inside a word, as in snake_case, is not emphasis.
        piece.opens = left && (mark == '*' || !right || is_punctuation(before));
        piece.closes = right && (mark == '*' || !left || is_punctuation(after));
        pieces.push_back(std::move(piece));
        return i + length;
    }

    static Inline as_text(const Piece &piece) {
        if (!piece.delimiter)
            return piece.node;
        Inline text(InlineKind::TEXT);
        text.range = piece.node.range;
        text.text = std::string(piece.count, piece.mark);
        return text;
    }

    // Pairs the delimiters and returns the finished nodes.
    static std::vector<Inline> finish(std::vector<Piece> &pieces) {
        std::vector<Piece> stack;
        for (Piece &piece : pieces) {
            while (piece.delimiter && piece.closes && piece.count > 0) {
                int opener = find_opener(stack, piece);
                if (opener < 0)
                    break;
                int used = stack[opener].count >= 2 && piece.count >= 2 ? 2 : 1;
                Inline node(used == 2 ? InlineKind::STRONG : InlineKind::EMPHASIS);
                for (std::size_t k = static_cast<std::size_t>(opener) + 1; k < stack.size(); ++k)
                    node.children.push_back(as_text(stack[k]));
                merge_text(node.children);
                stack.resize(opener + 1, Piece(Inline(InlineKind::TEXT)));

                Piece &open = stack[opener];
                open.count -= used;
                open.node.range.end -= used;
                node.range = {open.node.range.end, piece.node.range.start + used};
                piece.count -= used;
                piece.node.range.start += used;
                if (open.count == 0)
                    stack.pop_back();
                stack.emplace_back(std::move(node));
            }
            if (!piece.delimiter || piece.count > 0)
                stack.push_back(std::move(piece));
        }
        std::vector<Inline> out;
        for (const Piece &piece : stack)
            out.push_back(as_text(piece));
        merge_text(out);
        return out;
    }

    // The nearest run on the stack that can open what `closer` closes.
    static int find_opener(const std::vector<Piece> &stack, const Piece &closer) {
        for (int k = static_cast<int>(stack.size()) - 1; k >= 0; --k) {
            const Piece &open = stack[k];
            if (!open.delimiter || open.mark != closer.mark || !open.opens)
                continue;
            // CommonMark's rule of three: `*a**b*` is not `<em>a</em>*b*`.
            bool either = (open.opens && open.closes) || (closer.opens && closer.closes);
            if (either && (open.original + closer.original) % 3 == 0 &&
                (open.original % 3 != 0 || closer.original % 3 != 0))
                continue;
            return k;
        }
        return -1;
    }

    static void merge_text(std::vector<Inline> &nodes) {
        std::vector<Inline> merged;
        for (Inline &node : nodes) {
            if (node.kind == InlineKind::TEXT && !merged.empty() &&
                merged.back().kind == InlineKind::TEXT) {
                merged.back().text += node.text;
                merged.back().range.end = node.range.end;
            } else {
                merged.push_back(std::move(node));
            }
        }
        nodes = std::move(merged);
    }
};

} // namespace

std::vector<Inline> parse_inline(const std::string &text) {
    return InlineParser(text).parse(0, text.size());
}

std::string plain_text(const std::vector<Inline> &inlines) {
    std::string out;
    for (const Inline &node : inlines) {
        switch (node.kind) {
        case InlineKind::TEXT:
        case InlineKind::CODE: out += node.text; break;
        case InlineKind::AUTOLINK: out += node.target; break;
        case InlineKind::WIKILINK:
            out += node.children.empty() ? node.target : plain_text(node.children);
            break;
        default: out += plain_text(node.children); break;
        }
    }
    return out;
}

std::string plain_text(const std::string &text) {
    return plain_text(parse_inline(text));
}

std::string escape_text(const std::string &text) {
    auto at = [&](std::size_t i) { return i < text.size() ? text[i] : '\n'; };
    auto is_word = [&](std::size_t i) {
        return i < text.size() && (std::isalnum(static_cast<unsigned char>(text[i])) ||
                                   static_cast<unsigned char>(text[i]) >= 0x80);
    };
    std::string out;
    bool line_start = true;
    for (std::size_t i = 0; i < text.size(); ++i) {
        char c = text[i];
        char next = at(i + 1);
        bool escape = std::strchr("\\`*[]", c) != nullptr;
        // snake_case is not emphasis: `_` only matters at the edge of a word.
        if (c == '_')
            escape = !(i > 0 && is_word(i - 1) && is_word(i + 1));
        // `<` only starts a link or a tag when a name follows it.
        if (c == '<')
            escape = std::isalpha(static_cast<unsigned char>(next)) || next == '/' || next == '!';
        if (line_start) {
            // Characters that would start a heading, a quote or a list.
            bool spaced = is_whitespace(next);
            if (c == '>' || ((c == '#' || c == '-' || c == '+') && spaced))
                escape = true;
        }
        // "1. " at the start of a line would start a numbered list.
        if ((c == '.' || c == ')') && i > 0 && is_whitespace(next)) {
            std::size_t digits = i;
            while (digits > 0 && std::isdigit(static_cast<unsigned char>(text[digits - 1])))
                --digits;
            if (digits < i && (digits == 0 || text[digits - 1] == '\n'))
                escape = true;
        }
        if (escape)
            out += '\\';
        out += c;
        line_start = c == '\n';
    }
    return out;
}

} // namespace markdown
} // namespace weave