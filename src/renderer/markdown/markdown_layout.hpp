#pragma once

#include "markdown/markdown.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace openui::wx::detail {

// How upstream's Markdown styles place blocks, in CSS pixels, so the native layout can follow
// them without a browser. The values come from markDownRenderer.css and the TextContent
// overrides, which agree on every rule used here.
namespace markdown_layout {

constexpr int list_indent = 20;  // ul and ol pad their items by 20px
constexpr int quote_indent = 20; // a 4px bar, then 16px of padding
constexpr int quote_bar = 4;
constexpr int code_padding = 25; // a fenced block inside Markdown pads by 25px
constexpr int item_gap = 8;      // li margin-bottom, and a nested list's margin-top
constexpr int marker_gap = 6;    // between an outside list marker and its text
constexpr int card_padding = 16; // the card and sunk variants pad by 1rem
constexpr int card_radius = 8;

// The space above each block (none above the first), with sibling margins collapsed as a
// browser collapses them.
std::vector<int> gaps(const std::vector<MarkdownBlock>& blocks);

// How far a block's content starts from the left edge: list padding for each enclosing list
// and the bar and padding of each enclosing quote. An item's marker hangs in the last indent.
int indent(const MarkdownBlock& block);

// An item's marker: a disc for a bullet, the number and a dot for an ordered item.
std::string marker(const MarkdownBlock& item);

// Upstream quotes a block quote's text with curly marks: “ ” for a quote and ‘ ’ for a quote
// inside one. Returns the mark to put before the block's text and the one after it.
struct QuoteMarks {
    std::string open;
    std::string close;
};
std::vector<QuoteMarks> quote_marks(const std::vector<MarkdownBlock>& blocks);

} // namespace markdown_layout

// Pango markup for a run of inline spans, with the plain text a reader or test sees.
struct InlineMarkupStyle {
    // GTK label links: <a href> markup that GTK makes focusable. Without them the address
    // follows the link text, so the destination stays readable.
    bool native_links = false;
    std::string code_background; // "#rrggbb" behind inline code, as upstream's code pill
    std::string strong_weight = "bold";
    bool italic = false;         // a whole block in italics, as upstream sets quotes
    bool semibold = false;       // a heading's 600 weight
};

struct InlineMarkup {
    std::string markup;
    std::string plain;
    bool styled = false; // whether the markup differs from the escaped plain text
    bool linked = false; // whether it holds <a href> links
};

InlineMarkup inline_markup(const MarkdownInline& spans, const InlineMarkupStyle& style,
                           std::string_view before = {}, std::string_view after = {});

std::string escape_markup(std::string_view text);

} // namespace openui::wx::detail
