# Template Parser

## 1. Overview

The Template parser processes the template text declared inside a schema.

### Input

The dedented text of each schema template, obtained from either:

- An inline triple-quoted `"""` string.
- A file specified using `template from`.

### Output

The Template parser produces:

- A template representation.
- A collection of template holes and their associated information.
- A matcher representation.
- Markdown parsing information.
- Errors and warnings, if any.

The parser is used by the Checker to validate and process schema templates.

## 2. Template Hole Syntax

Template holes are written using the `${...}` syntax.

For example:

```markdown
# ${title}

Welcome to ${content}.
```

Here, `title` and `content` are template holes.

The Template parser identifies these expressions and replaces them with placeholder markers before passing the transformed text to the shared Markdown parser.

This approach allows the Markdown parser to recognise the context in which each hole appears.

For example:

| Template Input | Recognised Markdown Context |
|---|---|
| `<${link}>` | Autolink |
| `` `${command}` `` | Inline code |
| `Hello ${name}!` | Ordinary inline text |
| `[Website](<${link}>)` | Link destination |

## 3. Hole Positions

After Markdown parsing, the Template parser determines the syntactic position of each hole using the Markdown tree.

The `HolePosition` enum defines the recognised positions:

```cpp
enum class HolePosition {
    WHOLE_BLOCK,
    INLINE_TEXT,
    INSIDE_CODE,
    LINK_ADDRESS
};
```

| Hole Position | Description | Example |
|---|---|---|
| `WHOLE_BLOCK` | Hole occupies an entire Markdown block or line. | `${content}` |
| `INLINE_TEXT` | Hole appears within ordinary inline text. | `Hello ${name}!` |
| `INSIDE_CODE` | Hole occurs inside a code span or code block. | `` `${command}` `` |
| `LINK_ADDRESS` | Hole occurs inside a link destination. | `[Website](<${link}> )` |

The position information is used to determine the default type of an undeclared hole and the appropriate handling of its value.

## 4. Template Matcher

The Template parser generates a matcher representation from the template structure.

The matcher describes the relationship between literal template content and template holes.

It can contain:

- Literal text sections.
- Individual hole positions.
- Repeated-list holes.
- Optional-line sections.

This representation is used by subsequent processing stages to match content against the template.

## 5. Template Parsing Result

The Template parser returns a `TemplateResult`.

```cpp
struct TemplateResult {
    std::string source_text;
    std::string parsed_text;

    markdown::ParseResult markdown_tree;

    std::vector<Hole> holes;
    std::vector<MatcherPart> matcher;

    std::vector<std::string> errors;
    std::vector<std::string> warnings;

    bool ok() const {
        return errors.empty() && markdown_tree.ok();
    }
};
```

### Output Fields

| Field | Description |
|---|---|
| `source_text` | Original dedented template text. |
| `parsed_text` | Transformed template text in which valid holes are replaced with placeholder markers. |
| `markdown_tree` | Markdown parse result obtained by parsing the transformed template using the shared Markdown parser. |
| `holes` | Collection of template holes, including their names, types, positions, and associated information. |
| `matcher` | Matcher representation containing literal sections and hole-related matcher parts. |
| `errors` | Errors encountered during template processing. |
| `warnings` | Non-fatal issues detected during template processing. |

### `ok()` Method

```cpp
bool ok() const {
    return errors.empty() && markdown_tree.ok();
}
```

Returns `true` only when:

- No template-processing errors have been reported.
- The Markdown parser reports a successful parse.

## 6. Template Parsing Workflow

The Template parser follows these steps:

1. **Read template input:** Obtain the dedented text from the schema template or the specified file.
2. **Identify holes:** Find expressions written using `${...}`.
3. **Replace holes:** Replace valid holes with placeholder markers while preserving surrounding text.
4. **Parse Markdown:** Pass the transformed text to the shared Markdown parser.
5. **Determine hole positions:** Inspect the Markdown tree to identify the context of each hole.
6. **Determine hole types:** Use declarations and position information to determine the appropriate hole types.
7. **Generate matcher:** Construct matcher parts from the template and its holes.
8. **Collect diagnostics:** Record errors and warnings encountered during processing.

## 7. Relationship with the Markdown Parser

The Template parser does not implement its own Markdown syntax parser.

Instead, it reuses the Markdown parser:

```text
Schema Template
      |
      v
Identify ${...} holes
      |
      v
Replace holes with placeholder markers
      |
      v
Shared Markdown Parser
      |
      v
Markdown Tree
      |
      v
Determine Hole Positions and Types
      |
      v
Generate Matcher
      |
      v
TemplateResult
```

This separation keeps the responsibilities clear:

- **Markdown parser:** Recognises Markdown syntax and constructs the Markdown tree.
- **Template parser:** Recognises template holes, determines their contexts and types, and generates the matcher.

The resulting `TemplateResult` provides the information required by the Checker and subsequent template-processing stages.