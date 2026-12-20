#include "markdown/markdown_layout.hpp"

#include <algorithm>

namespace openui::wx::detail {
namespace markdown_layout {
namespace {

using Kind = MarkdownBlock::Kind;

constexpr int heading_margin = 18;       // h margin-bottom
constexpr int heading_text_margin = 8;   // h:has(+p) margin-bottom
constexpr int paragraph_margin = 18;     // p:has(+p) margin-bottom
constexpr int paragraph_list_margin = 8; // p:has(+ul), p:has(+ol)
constexpr int code_margin = 8;
constexpr int rule_margin = 48;
constexpr int quote_margin = 25;
constexpr int table_margin = 20;        // .openui-table-container margin-bottom
constexpr int bullet_list_margin = 24;  // ul margin-bottom
constexpr int ordered_list_margin = 20; // ol margin-bottom

bool ordered(const MarkdownBlock& item) { return item.number > 0; }

// The space below a block when the next block sits in the same list item or container, or
// opens a list there.
int own_bottom(const MarkdownBlock& previous, const MarkdownBlock& next) {
    switch (previous.kind) {
    case Kind::heading: return next.kind == Kind::paragraph ? heading_text_margin : heading_margin;
    case Kind::paragraph:
    case Kind::item:
        // An item's own text reads as its first paragraph; a list opening after either keeps
        // 8px (p:has(+ul) and li ul margin-top).
        if (next.kind == Kind::paragraph) return paragraph_margin;
        return next.kind == Kind::item ? paragraph_list_margin : 0;
    case Kind::code: return code_margin;
    case Kind::rule: return rule_margin;
    case Kind::table: return table_margin;
    }
    return 0;
}

int own_top(const MarkdownBlock& next) {
    switch (next.kind) {
    case Kind::code: return code_margin;
    case Kind::rule: return rule_margin;
    default: return 0;
    }
}

int list_end(bool ordered_list) { return ordered_list ? ordered_list_margin : bullet_list_margin; }

} // namespace

std::vector<int> gaps(const std::vector<MarkdownBlock>& blocks) {
    std::vector<int> result(blocks.size(), 0);
    // Whether the list open at each depth is ordered, for the margin it leaves when it ends.
    std::vector<bool> lists;
    for (std::size_t i = 0; i < blocks.size(); ++i) {
        const auto& next = blocks[i];
        const bool item = next.kind == Kind::item;
        if (i > 0) {
            const auto& previous = blocks[i - 1];
            const auto depth = static_cast<std::size_t>(next.depth);
            int bottom = 0;
            if (item && next.depth <= previous.depth && depth <= lists.size() && lists[depth - 1] != ordered(next)) {
                // An item of the other kind, which CommonMark starts as a new list.
                bottom = list_end(lists[depth - 1]);
            } else if (!item && next.depth < previous.depth) {
                // The lists deeper than the next block ended; the outermost keeps its margin.
                bottom = list_end(depth < lists.size() && lists[depth]);
            } else if (item && next.depth <= previous.depth) {
                // The next item of a list, after its previous item or a nested list's end.
                bottom = item_gap;
            } else {
                bottom = own_bottom(previous, next);
            }
            int gap = std::max(bottom, own_top(next));
            if (next.quote != previous.quote) gap = std::max(gap, quote_margin);
            result[i] = gap;
        }
        lists.resize(std::min(lists.size(), static_cast<std::size_t>(next.depth)));
        if (item) {
            lists.resize(static_cast<std::size_t>(next.depth));
            lists[next.depth - 1] = ordered(next);
        }
    }
    return result;
}

int indent(const MarkdownBlock& block) { return quote_indent * block.quote + list_indent * block.depth; }

std::string marker(const MarkdownBlock& item) {
    return item.number > 0 ? std::to_string(item.number) + "." : std::string("\xe2\x80\xa2");
}

std::vector<QuoteMarks> quote_marks(const std::vector<MarkdownBlock>& blocks) {
    std::vector<QuoteMarks> marks(blocks.size());
    const auto takes_marks = [](const MarkdownBlock& block) {
        return block.kind == Kind::paragraph || block.kind == Kind::heading || block.kind == Kind::item;
    };
    int deepest = 0;
    for (const auto& block : blocks) deepest = std::max(deepest, block.quote);
    for (int level = 1; level <= deepest; ++level) {
        const std::string open = level == 1 ? "\xe2\x80\x9c" : "\xe2\x80\x98";
        const std::string close = level == 1 ? "\xe2\x80\x9d" : "\xe2\x80\x99";
        for (std::size_t i = 0; i < blocks.size();) {
            if (blocks[i].quote < level) {
                ++i;
                continue;
            }
            std::size_t end = i;
            while (end < blocks.size() && blocks[end].quote >= level) ++end;
            // Outer marks come first before the text and last after it.
            if (takes_marks(blocks[i])) marks[i].open += open;
            if (takes_marks(blocks[end - 1])) marks[end - 1].close.insert(0, close);
            i = end;
        }
    }
    return marks;
}

} // namespace markdown_layout

std::string escape_markup(std::string_view text) {
    std::string result;
    result.reserve(text.size());
    for (const char c : text) {
        switch (c) {
        case '&': result += "&amp;"; break;
        case '<': result += "&lt;"; break;
        case '>': result += "&gt;"; break;
        case '"': result += "&quot;"; break;
        case '\'': result += "&#39;"; break;
        default: result += c;
        }
    }
    return result;
}

InlineMarkup inline_markup(const MarkdownInline& spans, const InlineMarkupStyle& style, std::string_view before,
                           std::string_view after) {
    InlineMarkup result;
    std::string body;
    const auto add = [&](std::string_view text) {
        result.plain += text;
        body += escape_markup(text);
    };
    add(before);
    for (const auto& span : spans) {
        const bool link = (span.format & md_link) != 0;
        const bool native = link && style.native_links;
        result.linked |= native;
        std::string open;
        std::string close;
        if (native) {
            open += "<a href=\"" + escape_markup(span.link) + "\">";
            close.insert(0, "</a>");
        }
        if (span.format & md_bold) {
            open += "<span weight=\"" + style.strong_weight + "\">";
            close.insert(0, "</span>");
        }
        if (span.format & md_italic) {
            open += "<i>";
            close.insert(0, "</i>");
        }
        if (span.format & md_strike) {
            open += "<s>";
            close.insert(0, "</s>");
        }
        const bool pill = (span.format & md_code) && !style.code_background.empty();
        if (pill) {
            // Upstream pads its code pill by 4px on each side: a narrow no-break space.
            open += "<span background=\"" + style.code_background + "\">\xe2\x80\xaf";
            close.insert(0, "\xe2\x80\xaf</span>");
        }
        result.styled |= !open.empty();
        body += open;
        add(span.text);
        body += close;
        // Without native links the address follows the text, so the destination stays readable.
        if (link && !native) add(" (" + span.link + ")");
    }
    add(after);
    if (style.italic) body = "<i>" + body + "</i>";
    if (style.semibold) body = "<span weight=\"600\">" + body + "</span>";
    result.styled |= style.italic || style.semibold;
    result.markup = std::move(body);
    return result;
}

} // namespace openui::wx::detail
