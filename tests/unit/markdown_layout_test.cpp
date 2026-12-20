#include "markdown/markdown_layout.hpp"

#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

using namespace openui::wx::detail;
namespace layout = openui::wx::detail::markdown_layout;

namespace {

int failures = 0;

void check(bool condition, const char* message) {
    if (!condition) {
        std::cerr << message << '\n';
        ++failures;
    }
}

std::string join(const std::vector<int>& values) {
    std::string out;
    for (const auto value : values) out += (out.empty() ? "" : " ") + std::to_string(value);
    return out;
}

// The gaps between the blocks of `source`, as upstream's stylesheet spaces them once a browser
// collapses neighbouring margins.
void expect_gaps(const char* source, const char* expected, const char* message) {
    const auto actual = join(layout::gaps(parse_markdown(source, {true, false})));
    if (actual != expected) {
        std::cerr << message << ": expected " << expected << ", got " << actual << '\n';
        ++failures;
    }
}

} // namespace

int main() {
    // h:has(+p) 8, p:has(+p) 18, p:has(+ul) 8, li 8, then ul's 24 below the list.
    expect_gaps("# Title\n\nOne\n\nTwo\n\n- a\n- b\n\nAfter", "0 8 18 8 8 24",
                "headings, paragraphs and a bullet list");
    // An ordered list leaves ol's 20px.
    expect_gaps("1. a\n2. b\n\nText", "0 8 20", "an ordered list");
    // A nested list opens 8px below its item's text and its parent list carries on 8px below.
    expect_gaps("- a\n  - b\n  - c\n- d\n\nEnd", "0 8 8 8 24", "a nested list");
    // A list that ends inside another hands the outer list's margin to what follows.
    expect_gaps("1. a\n   - b\n\nEnd", "0 8 20", "a bullet list nested in an ordered list");
    // A bullet after an ordered item starts a new list, below the ordered list's margin.
    expect_gaps("1. a\n- b", "0 20", "a list of the other kind");
    // Code keeps 8px each side, a rule 48px, a table 20px below.
    expect_gaps("Text\n\n```\nx\n```\n\n---\n\nEnd", "0 8 48 48", "code and a rule");
    expect_gaps("| a |\n| - |\n| 1 |\n\nAfter", "0 20", "a table");
    // A block quote's 25px margin holds where the quote begins and ends.
    expect_gaps("Before\n\n> Quoted\n\nAfter", "0 25 25", "a block quote");
    expect_gaps("", "", "an empty document");

    const auto nested = parse_markdown("> 1. one\n>    - two", {});
    check(nested.size() == 2 && layout::indent(nested[0]) == 40 && layout::indent(nested[1]) == 60,
          "indent adds 20px per quote and per list");
    check(layout::marker(nested[0]) == "1." && layout::marker(nested[1]) == "\xe2\x80\xa2",
          "ordered items show their number and bullets a disc");
    const auto numbered = parse_markdown("7. seven\n8. eight", {});
    check(numbered.size() == 2 && layout::marker(numbered[1]) == "8.", "an ordered list keeps its start number");

    // “ ” wrap the text of a quote and ‘ ’ a quote inside it; code and rules take no marks.
    const auto quotes = parse_markdown("> Outer\n>\n> > Inner\n\nPlain\n\n> ```\n> x\n> ```", {});
    const auto marks = layout::quote_marks(quotes);
    check(quotes.size() == 4 && marks.size() == 4, "quote fixture parsed");
    if (marks.size() == 4) {
        check(marks[0].open == "\xe2\x80\x9c" && marks[0].close.empty(), "a quote opens with a double mark");
        check(marks[1].open == "\xe2\x80\x98" && marks[1].close == "\xe2\x80\x99\xe2\x80\x9d",
              "a nested quote closes inner marks before outer ones");
        check(marks[2].open.empty() && marks[2].close.empty(), "text outside a quote takes no marks");
        check(marks[3].open.empty() && marks[3].close.empty(), "a quoted code block takes no marks");
    }

    const auto spans =
        parse_markdown("**b** *i* ~~s~~ `c` [l](https://x.example/?a=1&b=\"2\") <&>", {true, false})[0].spans;
    InlineMarkupStyle style;
    style.native_links = true;
    style.code_background = "#eeeeee";
    style.strong_weight = "560";
    const auto native = inline_markup(spans, style);
    check(native.plain == "b i s c l <&>", "plain text drops the markup");
    check(native.styled && native.linked, "styled native links are reported");
    check(native.markup.find("<span weight=\"560\">b</span>") != std::string::npos
              && native.markup.find("<i>i</i>") != std::string::npos
              && native.markup.find("<s>s</s>") != std::string::npos
              && native.markup.find("<span background=\"#eeeeee\">\xe2\x80\xaf"
                                    "c\xe2\x80\xaf</span>")
                  != std::string::npos,
          "strong, emphasis, strike and code map to Pango markup");
    check(native.markup.find("<a href=\"https://x.example/?a=1&amp;b=&quot;2&quot;\">l</a>") != std::string::npos
              && native.markup.ends_with(" &lt;&amp;&gt;"),
          "link addresses and text are escaped");

    const auto plain = inline_markup(spans, {});
    check(!plain.linked && plain.plain.find("l (https://x.example/?a=1&b=\"2\")") != std::string::npos,
          "without native links the address follows the text");
    InlineMarkupStyle heading;
    heading.italic = true;
    heading.semibold = true;
    const auto quoted = inline_markup(parse_markdown("Said")[0].spans, heading, "\xe2\x80\x9c", "\xe2\x80\x9d");
    check(quoted.plain == "\xe2\x80\x9cSaid\xe2\x80\x9d" && quoted.styled
              && quoted.markup == "<span weight=\"600\"><i>\xe2\x80\x9cSaid\xe2\x80\x9d</i></span>",
          "block styles wrap the marks and the text");
    const auto bare = inline_markup(parse_markdown("a < b")[0].spans, {});
    check(!bare.styled && bare.markup == "a &lt; b", "unstyled text is only escaped");
    check(escape_markup("&<>\"'") == "&amp;&lt;&gt;&quot;&#39;", "markup escaping covers every special character");
    return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
