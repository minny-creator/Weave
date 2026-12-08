#include "template/template.h"

#include <cctype>
#include <fstream>
#include <sstream>
#include <unordered_map>

#include "markdown/markdown.h"

namespace weave {

namespace {

// A template before it is split into lines: literal text and hole names.
struct RawPiece {
    std::string text;
    bool hole;
};

bool is_blank(const std::string &text) {
    return text.find_first_not_of(" \t\r") == std::string::npos;
}

std::string trim(const std::string &text) {
    std::size_t start = text.find_first_not_of(" \t\r");
    if (start == std::string::npos)
        return "";
    return text.substr(start, text.find_last_not_of(" \t\r") - start + 1);
}

std::string trim_left(const std::string &text) {
    std::size_t start = text.find_first_not_of(" \t");
    return start == std::string::npos ? "" : text.substr(start);
}

std::vector<RawPiece> inline_template(const TemplateNode &node) {
    std::vector<RawPiece> pieces;
    for (const TemplatePart &part : node.parts) {
        if (part.kind == TemplatePartKind::LITERAL) {
            pieces.push_back({part.text_or_var, false});
        } else if (auto *name = dynamic_cast<const VarExprNode *>(part.expression.get())) {
            pieces.push_back({name->name, true});
        } else {
            pieces.push_back({part.text_or_var, true});
        }
    }
    return pieces;
}

// A template kept in a Markdown file: `${name}` is a hole and `\${` is the
// two characters themselves.
std::vector<RawPiece> file_template(const std::string &text) {
    std::vector<RawPiece> pieces;
    std::string literal;
    std::size_t i = 0;
    while (i < text.size()) {
        if (text.compare(i, 3, "\\${") == 0) {
            literal += "${";
            i += 3;
        } else if (text.compare(i, 2, "${") == 0 && text.find('}', i) != std::string::npos) {
            std::size_t close = text.find('}', i);
            if (!literal.empty())
                pieces.push_back({literal, false});
            literal.clear();
            pieces.push_back({trim(text.substr(i + 2, close - i - 2)), true});
            i = close + 1;
        } else {
            literal += text[i++];
        }
    }
    if (!literal.empty())
        pieces.push_back({literal, false});
    return pieces;
}

// Cuts the pieces at every line break, giving the pieces of each line.
std::vector<std::vector<RawPiece>> split_lines(const std::vector<RawPiece> &pieces) {
    std::vector<std::vector<RawPiece>> lines(1);
    for (const RawPiece &piece : pieces) {
        if (piece.hole) {
            lines.back().push_back(piece);
            continue;
        }
        std::size_t start = 0;
        while (true) {
            std::size_t end = piece.text.find('\n', start);
            std::string part = piece.text.substr(start, end - start);
            if (!part.empty())
                lines.back().push_back({part, false});
            if (end == std::string::npos)
                break;
            lines.emplace_back();
            start = end + 1;
        }
    }
    return lines;
}

std::string placeholder(int hole) {
    return "weave:hole" + std::to_string(hole);
}

// Finds what kind of inline node each placeholder ended up in.
void find_spots(const std::vector<markdown::Inline> &inlines, std::vector<Hole> &holes,
                const std::vector<int> &on_line) {
    for (const markdown::Inline &node : inlines) {
        for (int hole : on_line) {
            std::string mark = placeholder(hole);
            if (node.kind == markdown::InlineKind::CODE &&
                node.text.find(mark) != std::string::npos)
                holes[hole].spot = Spot::CODE;
            else if (node.target.find(mark) != std::string::npos)
                holes[hole].spot = Spot::ADDRESS;
        }
        find_spots(node.children, holes, on_line);
    }
}

bool is_fence(const std::string &line) {
    std::string start = trim(line).substr(0, 3);
    return start == "```" || start == "~~~";
}

class Compiler {
public:
    Compiler(const std::string &folder, struct diagnostics *diag, Schemas *out)
        : folder(folder), diag(diag), out(out) {}

    void add(const SchemaNode *decl) {
        auto schema = std::make_unique<Schema>();
        schema->name = decl->name;
        schema->decl = decl;
        by_name[decl->name] = schema.get();
        out->all.push_back(std::move(schema));
    }

    void compile_all() {
        for (auto &schema : out->all)
            compile(schema.get());
    }

private:
    std::string folder;
    struct diagnostics *diag;
    Schemas *out;
    std::unordered_map<std::string, Schema *> by_name;
    std::unordered_map<const Schema *, bool> done;

    void error(const Schema &schema, const std::string &message) {
        diag_report(diag, SEV_ERROR, schema.decl->loc, "schema '%s': %s", schema.name.c_str(),
                    message.c_str());
    }

    void compile(Schema *schema) {
        if (done[schema])
            return;
        done[schema] = true;
        const SchemaNode &decl = *schema->decl;

        // `schema ToRead = Book where ...` starts as a copy of Book.
        auto base = by_name.find(decl.parent_schema);
        if (base != by_name.end() && base->second != schema) {
            compile(base->second);
            schema->has_template = base->second->has_template;
            schema->lines = base->second->lines;
            schema->holes = base->second->holes;
            schema->properties = base->second->properties;
            schema->conditions = base->second->conditions;
        }
        for (const auto &field : decl.frontmatter_fields)
            schema->properties.push_back({field.second, type_info(field.first)});
        if (decl.where_condition)
            schema->conditions.push_back(decl.where_condition.get());
        if (decl.template_body)
            compile_template(schema, *decl.template_body);
    }

    void compile_template(Schema *schema, const TemplateNode &node) {
        std::vector<RawPiece> pieces;
        if (node.is_external) {
            std::ifstream in(folder + "/" + node.external_path);
            if (!in) {
                error(*schema, "cannot read the template file '" + node.external_path + "'");
                return;
            }
            std::stringstream text;
            text << in.rdbuf();
            pieces = file_template(text.str());
        } else {
            pieces = inline_template(node);
        }

        schema->has_template = true;
        schema->lines.clear();
        schema->holes.clear();
        bool in_code = false, blank_before = false;
        for (const std::vector<RawPiece> &raw : split_lines(pieces)) {
            std::string literal;
            bool has_hole = false;
            for (const RawPiece &piece : raw) {
                has_hole = has_hole || piece.hole;
                if (!piece.hole)
                    literal += piece.text;
            }
            bool fence = is_fence(literal);
            if (!has_hole && is_blank(literal) && !in_code) {
                blank_before = true;
                continue;
            }
            Line line = compile_line(schema, raw, in_code || fence);
            line.blank_before = blank_before && !schema->lines.empty();
            schema->lines.push_back(std::move(line));
            blank_before = false;
            if (fence)
                in_code = !in_code;
        }
    }

    Line compile_line(Schema *schema, const std::vector<RawPiece> &raw, bool verbatim) {
        Line line;
        line.verbatim = verbatim;
        int index = static_cast<int>(schema->lines.size());
        std::vector<int> on_line;
        std::string with_placeholders;
        for (const RawPiece &raw_piece : raw) {
            Piece piece;
            if (raw_piece.hole) {
                piece.hole = add_hole(schema, raw_piece.text, index);
                on_line.push_back(piece.hole);
                with_placeholders += placeholder(piece.hole);
            } else {
                piece.text = raw_piece.text;
                with_placeholders += raw_piece.text;
            }
            line.pieces.push_back(std::move(piece));
        }

        if (!verbatim)
            normalise(line);
        // A hole alone on its line stands for blocks. Inside a code block
        // it is one line of the code.
        line.block = !verbatim && line.pieces.size() == 1 && line.pieces[0].hole >= 0;

        // Where each hole sits decides its default type.
        bool table_row = !verbatim && trim(with_placeholders).rfind('|', 0) == 0;
        if (!line.block && !verbatim)
            find_spots(markdown::parse_inline(with_placeholders), schema->holes, on_line);
        for (int h : on_line) {
            Hole &hole = schema->holes[h];
            if (line.block)
                hole.spot = Spot::BLOCK;
            else if (verbatim)
                hole.spot = Spot::CODE;
            else if (table_row && hole.spot == Spot::LINE)
                hole.spot = Spot::CELL;
            set_type(schema, hole);
            line.repeats = line.repeats || hole.type.list;
            line.optional = line.optional || hole.type.optional;

            // Schemas and built-in types such as Block start with a capital.
            bool blocks_only = std::isupper(static_cast<unsigned char>(hole.type.item[0]));
            if (blocks_only && !line.block)
                error(*schema, "part '" + hole.name + "' holds blocks, so its hole must be " +
                                   "alone on its line");
            if (hole.type.list && on_line.size() > 1)
                error(*schema, "the list '" + hole.name + "' must be the only hole on its line");
        }
        return line;
    }

    // Removes the indentation and the spaces at the end of the line, and
    // writes its bullet as `-`.
    static void normalise(Line &line) {
        Piece &first = line.pieces.front();
        if (first.hole < 0) {
            first.text = trim_left(first.text);
            // In `*${tagline}*` the star opens emphasis: a bullet needs a
            // space after it, and here a hole follows.
            bool before_hole = first.text.size() == 1 && line.pieces.size() > 1;
            if (!before_hole)
                first.text = normal_line(first.text);
            if (first.text.empty())
                line.pieces.erase(line.pieces.begin());
        }
        if (line.pieces.empty())
            return;
        Piece &last = line.pieces.back();
        if (last.hole < 0) {
            last.text.erase(last.text.find_last_not_of(" \t\r") + 1);
            if (last.text.empty())
                line.pieces.pop_back();
        }
    }

    int add_hole(Schema *schema, const std::string &name, int line) {
        if (schema->hole(name) >= 0)
            error(*schema, "part '" + name + "' appears twice in the template");
        Hole hole;
        hole.name = name;
        hole.line = line;
        schema->holes.push_back(std::move(hole));
        return static_cast<int>(schema->holes.size()) - 1;
    }

    // The declared type of the hole, or `text` inside code and addresses and
    // `md` anywhere else.
    void set_type(Schema *schema, Hole &hole) {
        hole.type.item = hole.spot == Spot::CODE || hole.spot == Spot::ADDRESS ? "text" : "md";
        for (const Schema *s = schema; s; s = parent(s)) {
            for (const auto &field : s->decl->body_fields)
                if (field.second == hole.name)
                    hole.type = type_info(field.first);
        }
        auto found = by_name.find(hole.type.item);
        if (found != by_name.end()) {
            compile(found->second);
            hole.schema = found->second;
        }
    }

    const Schema *parent(const Schema *schema) const {
        auto found = by_name.find(schema->decl->parent_schema);
        return found == by_name.end() || found->second == schema ? nullptr : found->second;
    }
};

} // namespace

TypeInfo type_info(const DataType &type) {
    TypeInfo info;
    std::string text = type.base_type;
    if (type.kind == DataTypeKind::GENERIC)
        text += "<" + type.inner_type + ">";
    // Peel `optional<` and `list<` off the front, at most one of each.
    auto peel = [&](const char *wrapper) {
        std::string open = std::string(wrapper) + "<";
        if (text.compare(0, open.size(), open) != 0 || text.back() != '>')
            return false;
        text = text.substr(open.size(), text.size() - open.size() - 1);
        return true;
    };
    info.optional = peel("optional");
    info.list = peel("list");
    info.item = text;
    return info;
}

int Schema::hole(const std::string &part) const {
    for (std::size_t i = 0; i < holes.size(); ++i)
        if (holes[i].name == part)
            return static_cast<int>(i);
    return -1;
}

const Schema *Schemas::find(const std::string &name) const {
    for (const auto &schema : all)
        if (schema->name == name)
            return schema.get();
    return nullptr;
}

bool compile_schemas(const ProgramNode *program, const std::string &folder,
                     struct diagnostics *diag, Schemas *out) {
    int errors = diag_error_count(diag);
    Compiler compiler(folder, diag, out);
    for (const auto &statement : program->statements)
        if (auto *schema = dynamic_cast<const SchemaNode *>(statement.get()))
            compiler.add(schema);
    compiler.compile_all();
    return diag_error_count(diag) == errors;
}

void normalise_bullet(std::string &text, std::size_t start, std::size_t end) {
    std::size_t i = start;
    // Skip the `>` of every quote the line is inside, then look for a bullet.
    while (i < end && (text[i] == ' ' || text[i] == '\t' || text[i] == '>'))
        ++i;
    bool bullet = i < end && (text[i] == '*' || text[i] == '+');
    if (bullet && (i + 1 == end || text[i + 1] == ' '))
        text[i] = '-';
}

std::string normal_line(const std::string &line) {
    std::string out = line;
    normalise_bullet(out, 0, out.size());
    return out;
}

const char *spot_name(Spot spot) {
    switch (spot) {
    case Spot::BLOCK: return "block";
    case Spot::LINE: return "line";
    case Spot::CODE: return "code";
    case Spot::ADDRESS: return "address";
    case Spot::CELL: return "cell";
    }
    return "?";
}

} // namespace weave