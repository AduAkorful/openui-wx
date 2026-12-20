#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace openui::wx::detail {

enum MarkdownFormat : unsigned {
    md_plain = 0, md_bold = 1, md_italic = 2, md_code = 4, md_link = 8, md_strike = 16
};

struct MarkdownSpan {
    std::string text; // A '\n' is a line break inside the block.
    unsigned format = md_plain;
    std::string link; // The http or https destination of an md_link span.
};

using MarkdownInline = std::vector<MarkdownSpan>;

enum class MarkdownAlign : unsigned char { none, left, center, right };
enum class MarkdownTask : unsigned char { none, open, done };

struct MarkdownTable {
    std::vector<MarkdownAlign> align;
    // rows[0] is the header. Every row has one cell per column.
    std::vector<std::vector<MarkdownInline>> rows;
};

struct MarkdownBlock {
    enum class Kind : unsigned char { paragraph, heading, item, code, table, rule };
    Kind kind = Kind::paragraph;
    MarkdownInline spans; // A paragraph's, heading's or item's own text.
    int level = 0;        // A heading's level, 1 to 6.
    int depth = 0;        // List nesting: an item and the blocks inside it are at depth 1 or more.
    int quote = 0;        // Block quote nesting.
    int number = 0;       // An ordered item's number as shown; 0 for a bullet.
    MarkdownTask task = MarkdownTask::none;
    std::string language; // The first word of a fenced code block's info string.
    std::string code;     // A code block's text, its lines joined by '\n'.
    MarkdownTable table;
};

struct MarkdownOptions {
    // GitHub Flavored Markdown: tables, task items, ~~strikethrough~~ and bare web addresses
    // as links, as remark-gfm adds them upstream.
    bool gfm = false;
    // A newline inside a paragraph is a line break, as remark-breaks makes it; otherwise it
    // reads as a space, as in CommonMark.
    bool breaks = false;
};

// A bounded CommonMark block and inline subset, operating on UTF-8 bytes. Only ASCII
// punctuation is parsed, so UTF-8 scalars are never split when emitting formatted spans.
// A link to an http or https address becomes an md_link span; any other destination stays
// inert text with the address shown after the label. Raw HTML and image syntax stay literal.
std::vector<MarkdownBlock> parse_markdown(std::string_view source, MarkdownOptions options = {});

// Markdown read as one run of inline text, as upstream's InlineMarkdownRenderer reads it for
// card text: GitHub Flavored Markdown whose newlines are line breaks, with the paragraphs,
// headings and list items it holds run together, separated by spaces. A list item's marker
// is dropped, as upstream renders its items as bare fragments. Upstream passes remark-breaks
// a `breaks: false` option, which remark-breaks 4 does not read.
MarkdownInline inline_markdown(std::string_view source);

// A block's or cell's text without formatting.
std::string plain_text(const MarkdownInline& spans);

} // namespace openui::wx::detail
