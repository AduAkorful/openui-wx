#include "markdown/markdown.hpp"

#include <cstdlib>
#include <iostream>

using namespace openui::wx::detail;

namespace {

void check(bool condition, const char* message) {
    if (!condition) {
        std::cerr << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}

std::string plain(const MarkdownLine& line) {
    std::string result;
    for (const auto& span : line.spans) result += span.text;
    return result;
}

} // namespace

int main() {
    const auto document = parse_markdown(R"(# Café
**Bold** *italic* `code` ***both***
- List
> Quote
1. Ordered
```cpp
**literal** <script>
```
[Docs](https://example.invalid)
![Alt](file:///secret)
<script>alert(1)</script>
\*escaped* and file_name
**unfinished
)");
    check(document.size() == 12, "line structure and fences");
    check(document[0].heading == 1 && plain(document[0]) == "Café", "Unicode heading");
    const auto& inline_runs = document[1].spans;
    check(inline_runs.size() == 7 && inline_runs[0].format == md_bold && inline_runs[2].format == md_italic
          && inline_runs[4].format == md_code && inline_runs[6].format == (md_bold | md_italic), "inline styles");
    check(plain(document[2]) == "• List" && document[3].quote && plain(document[3]) == "Quote", "list and quote");
    check(plain(document[4]) == "1. Ordered" && document[5].code
          && plain(document[5]) == "**literal** <script>", "ordered marker and literal fenced code");
    check(document[6].spans.size() == 1 && document[6].spans[0].format == md_link
          && document[6].spans[0].text == "Docs" && document[6].spans[0].link == "https://example.invalid",
          "a web link becomes a link span");
    check(plain(document[7]) == "![Alt](file:///secret)" && plain(document[8]) == "<script>alert(1)</script>",
          "image and raw HTML syntax remain literal");
    check(plain(document[9]) == "*escaped* and file_name" && plain(document[10]) == "**unfinished",
          "escapes and incomplete delimiters");
    const auto links = parse_markdown("[a](HTTPS://one.example)[b](https://two.example) [mail](mailto:x@example.com)");
    check(links.size() == 1 && links[0].spans.size() == 3 && links[0].spans[0].link == "HTTPS://one.example"
          && links[0].spans[1].link == "https://two.example" && links[0].spans[2].format == md_plain
          && plain(links[0]).ends_with(" mail (mailto:x@example.com)"),
          "adjacent links stay apart and other schemes stay inert");
    const auto incomplete = parse_markdown("~~~\n**incomplete**");
    check(incomplete.size() == 1 && incomplete[0].code && plain(incomplete[0]) == "**incomplete**",
          "open fence stays literal");
    const auto windows = parse_markdown("One\r\nTwo\rThree");
    check(windows.size() == 3 && plain(windows[2]) == "Three", "newline normalization");
    std::string many;
    for (int i = 0; i < 600; ++i) many += "*x* ";
    const auto bounded = parse_markdown(many);
    check(plain(bounded.back()) == "[Inline Markdown formatting limit reached]", "format bound is visible");
}
