#include "markdown/markdown.hpp"

#include <cstdlib>
#include <iostream>
#include <string>
#include <string_view>

using namespace openui::wx::detail;

namespace {

int failures = 0;

void check(bool condition, const char* message) {
    if (!condition) {
        std::cerr << message << '\n';
        ++failures;
    }
}

// Inline runs as the reference dump writes them: plain text, or [flags:text] with b(old)
// c(ode) i(talic) s(trike) and @url for a link, neighbours with the same flags merged.
std::string flat(const MarkdownInline& spans) {
    std::string out, key, text;
    const auto flush = [&] {
        if (text.empty()) return;
        out += key.empty() ? text : "[" + key + ":" + text + "]";
        text.clear();
    };
    for (const auto& span : spans) {
        std::string flags;
        if (span.format & md_bold) flags += 'b';
        if (span.format & md_code) flags += 'c';
        if (span.format & md_italic) flags += 'i';
        if (span.format & md_strike) flags += 's';
        if (span.format & md_link) flags += "@" + span.link;
        if (flags != key) {
            flush();
            key = flags;
        }
        for (const char c : span.text) {
            if (c == '\n')
                text += "⏎";
            else
                text += c;
        }
    }
    flush();
    return out;
}

std::string json(std::string_view text) {
    std::string out = "\"";
    for (const char c : text) {
        if (c == '"' || c == '\\') out += '\\';
        if (c == '\n')
            out += "\\n";
        else
            out += c;
    }
    return out + "\"";
}

std::string dump(const std::vector<MarkdownBlock>& blocks) {
    std::string out;
    for (const auto& block : blocks) {
        const auto pad = "d" + std::to_string(block.depth) + " q" + std::to_string(block.quote) + " ";
        switch (block.kind) {
        case MarkdownBlock::Kind::paragraph: out += pad + "p: " + flat(block.spans); break;
        case MarkdownBlock::Kind::heading:
            out += pad + "h" + std::to_string(block.level) + ": " + flat(block.spans);
            break;
        case MarkdownBlock::Kind::rule: out += pad + "hr"; break;
        case MarkdownBlock::Kind::code: out += pad + "code[" + block.language + "]: " + json(block.code); break;
        case MarkdownBlock::Kind::item:
            out += pad + "item " + (block.number ? std::to_string(block.number) + "." : "•") + " "
                + (block.task == MarkdownTask::done       ? "[x] "
                       : block.task == MarkdownTask::open ? "[ ] "
                                                          : "");
            if (!block.spans.empty()) out += "\n" + pad + "p: " + flat(block.spans);
            break;
        case MarkdownBlock::Kind::table: {
            out += pad + "table [";
            for (std::size_t i = 0; i < block.table.align.size(); ++i) {
                if (i) out += ',';
                const auto align = block.table.align[i];
                out += align == MarkdownAlign::left  ? "\"left\""
                    : align == MarkdownAlign::center ? "\"center\""
                    : align == MarkdownAlign::right  ? "\"right\""
                                                     : "null";
            }
            out += "]";
            for (const auto& row : block.table.rows) {
                out += "\n" + pad + "  | ";
                for (std::size_t i = 0; i < row.size(); ++i) out += (i ? " | " : "") + flat(row[i]);
            }
            break;
        }
        }
        out += '\n';
    }
    if (!out.empty()) out.pop_back();
    return out;
}

struct Case {
    const char* name;
    bool gfm;
    const char* source;
    const char* expected;
};

// Each sample's expected structure is what upstream's own parser produces for it.
constexpr Case cases[] = {
#include "markdown_cases.inc"
};

} // namespace

int main() {
    for (const auto& sample : cases) {
        const auto actual = dump(parse_markdown(sample.source, {sample.gfm, sample.gfm}));
        if (actual != sample.expected) {
            std::cerr << "case \"" << sample.name << "\" differs from upstream's parser\n--- expected\n"
                      << sample.expected << "\n--- actual\n"
                      << actual << "\n";
            ++failures;
        }
    }

    // Image syntax and raw HTML stay literal text, where upstream would load or inject them.
    const auto inert = parse_markdown("![Alt](file:///secret)\n\n<script>alert(1)</script>", {true, true});
    check(inert.size() == 2 && plain_text(inert[0].spans) == "![Alt](file:///secret)"
              && plain_text(inert[1].spans) == "<script>alert(1)</script>",
          "image and raw HTML syntax remain literal");
    const auto links = parse_markdown("[a](HTTPS://one.example)[b](https://two.example) [mail](mailto:x@example.com)");
    check(links.size() == 1 && links[0].spans.size() == 3 && links[0].spans[0].link == "HTTPS://one.example"
              && links[0].spans[1].link == "https://two.example" && links[0].spans[2].format == md_plain
              && plain_text(links[0].spans).ends_with(" mail (mailto:x@example.com)"),
          "adjacent links stay apart and other schemes stay inert with their address shown");
    // Card text is one inline run, as upstream's InlineMarkdownRenderer flattens its blocks.
    check(flat(inline_markdown("**Revenue** up\nby *5%*")) == "[b:Revenue] up⏎by [i:5%]",
          "inline Markdown keeps its formatting and line breaks");
    check(flat(inline_markdown("# Title\n\n- one\n- two")) == "Title one two",
          "inline Markdown runs headings and list items together without markers");
    check(flat(inline_markdown("See [docs](https://example.com) and `code`"))
              == "See [@https://example.com:docs] and [c:code]",
          "inline Markdown keeps links and code");
    check(inline_markdown("").empty() && flat(inline_markdown("+12%")) == "+12%", "plain card text stays as written");
    const auto windows = parse_markdown("One\r\n\r\nTwo\r\rThree");
    check(windows.size() == 3 && plain_text(windows[2].spans) == "Three", "newline normalization");
    std::string many;
    for (int i = 0; i < 600; ++i) many += "*x* ";
    const auto bounded = parse_markdown(many);
    check(plain_text(bounded.back().spans) == "[Inline Markdown formatting limit reached]", "format bound is visible");
    std::string deep;
    for (int i = 0; i < 100; ++i) deep += "> ";
    const auto nested = parse_markdown(deep + "- - - x");
    check(!nested.empty() && nested.back().quote <= 32, "container nesting is bounded");
    std::string wide = "|";
    std::string rule = "|";
    for (int i = 0; i < 100; ++i) {
        wide += " c |";
        rule += "---|";
    }
    const auto table = parse_markdown(wide + "\n" + rule + "\n" + wide, {true, false});
    check(table.size() == 1 && table[0].kind == MarkdownBlock::Kind::table && table[0].table.align.size() == 64
              && table[0].table.rows.size() == 2 && table[0].table.rows[1].size() == 64,
          "table columns are bounded");
    std::string tall = "| a | b | c | d |\n|---|---|---|---|\n";
    for (int i = 0; i < 300; ++i) tall += "| 1 | 2 | 3 | 4 |\n";
    const auto rows = parse_markdown(tall + "\nAfter", {true, false});
    check(rows.size() == 3 && rows[0].table.rows.size() == 256
              && plain_text(rows[1].spans) == "[Table row limit reached]"
              && rows[1].kind == MarkdownBlock::Kind::paragraph && plain_text(rows[2].spans) == "After",
          "table cells are bounded and the cut is shown");
    return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
