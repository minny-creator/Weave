#ifndef WEAVE_TEMPLATE_TEMPLATE_H
#define WEAVE_TEMPLATE_TEMPLATE_H

#include <memory>
#include <string>
#include <vector>

#include "ast/ast.h"
#include "common/diagnostics.h"

// Compiles each schema of a program into the form the runtime uses: the
// template as a list of lines made of literal text and holes, the type of
// every hole, the frontmatter properties and the `where` conditions.

namespace weave {

struct Schema;

// A declared type taken apart: optional<list<text>> is optional, a list, and
// its items are "text".
struct TypeInfo {
    bool optional = false;
    bool list = false;
    std::string item;
};

TypeInfo type_info(const DataType &type);

// Where a hole sits in the template. It decides the type of a hole with no
// declaration and how a value written into the hole is escaped.
enum class Spot {
    BLOCK,   // alone on its line: stands for whole blocks
    LINE,    // in a paragraph, a heading or a list item
    CODE,    // inside backticks or a code block
    ADDRESS, // the address of a link, as in <${link}>
    CELL     // in a table row
};

struct Hole {
    std::string name;
    TypeInfo type;
    const Schema *schema = nullptr; // set when the items are of another schema
    Spot spot = Spot::LINE;
    int line = 0; // index of the template line it is on
};

// A template line is a sequence of pieces: literal text, or a hole.
struct Piece {
    std::string text;
    int hole = -1; // index into Schema::holes, or -1 for literal text
};

struct Line {
    std::vector<Piece> pieces;
    bool blank_before = false; // an empty line separates it from the line above
    bool verbatim = false;     // inside a code block: compared character by character
    bool repeats = false;      // holds a list hole: matches any number of lines or blocks
    bool optional = false;     // holds an optional hole: may be missing from the note
    bool block = false;        // a single hole alone on the line
};

struct DeclaredProperty {
    std::string name;
    TypeInfo type;
};

struct Schema {
    std::string name;
    const SchemaNode *decl = nullptr;

    bool has_template = false; // without one, any body matches
    std::vector<Line> lines;   // the template without its empty lines
    std::vector<Hole> holes;

    std::vector<DeclaredProperty> properties; // the frontmatter block
    // Its own `where` condition and those of the schemas it was made from.
    std::vector<const ExprNode *> conditions;
    int frame_size = 1; // slots needed to evaluate the conditions; slot 0 is the note

    // Index of the hole with this name, or -1.
    int hole(const std::string &part) const;
};

struct Schemas {
    std::vector<std::unique_ptr<Schema>> all;

    const Schema *find(const std::string &name) const;
};

// Compiles every schema in the program. `folder` is where the program is,
// for `template from "file.md"`. Returns false if an error was reported.
bool compile_schemas(const ProgramNode *program, const std::string &folder,
                     struct diagnostics *diag, Schemas *out);

// A line as the matcher compares it: a `*` or `+` bullet is written as `-`.
// The length does not change, so offsets stay valid. The first form changes
// the line text[start, end) in place.
void normalise_bullet(std::string &text, std::size_t start, std::size_t end);
std::string normal_line(const std::string &line);

const char *spot_name(Spot spot);

} // namespace weave

#endif