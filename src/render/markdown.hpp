#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace openui::wx::detail {

enum MarkdownFormat : unsigned {
    md_plain = 0, md_bold = 1, md_italic = 2, md_code = 4
};

struct MarkdownSpan {
    std::string text;
    unsigned format = md_plain;
};

struct MarkdownLine {
    std::vector<MarkdownSpan> spans;
    int heading = 0;
    bool quote = false;
    bool code = false;
};

// A bounded display subset, operating on UTF-8 bytes. Only ASCII punctuation
// is parsed, so UTF-8 scalars are never split when emitting formatted spans.
std::vector<MarkdownLine> parse_markdown(std::string_view source);

} // namespace openui::wx::detail
