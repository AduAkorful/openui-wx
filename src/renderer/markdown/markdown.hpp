#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace openui::wx::detail {

enum MarkdownFormat : unsigned {
    md_plain = 0, md_bold = 1, md_italic = 2, md_code = 4, md_link = 8
};

struct MarkdownSpan {
    std::string text;
    unsigned format = md_plain;
    std::string link; // The http or https destination of an md_link span.
};

struct MarkdownLine {
    std::vector<MarkdownSpan> spans;
    int heading = 0;
    bool quote = false;
    bool code = false;
};

// A bounded display subset, operating on UTF-8 bytes. Only ASCII punctuation
// is parsed, so UTF-8 scalars are never split when emitting formatted spans.
// A link to an http or https address becomes an md_link span; any other
// destination stays inert text with the address shown after the label.
std::vector<MarkdownLine> parse_markdown(std::string_view source);

} // namespace openui::wx::detail
