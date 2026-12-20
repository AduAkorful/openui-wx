#include "markdown/markdown.hpp"

#include <algorithm>
#include <cctype>
#include <string>

namespace openui::wx::detail {
namespace {

constexpr std::size_t inline_limit = 1024;
constexpr std::size_t format_limit = 512;

bool space(char c) { return c == ' ' || c == '\t'; }

bool web_link(std::string_view url) {
    const auto scheme = url.substr(0, std::min<std::size_t>(url.size(), 8));
    std::string lower(scheme);
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return lower.starts_with("http://") || lower.starts_with("https://");
}
bool punctuation(char c) {
    return c >= 33 && c <= 126 && std::ispunct(static_cast<unsigned char>(c)) != 0;
}

void append(MarkdownLine& line, std::string_view text, unsigned format = md_plain) {
    if (text.empty()) return;
    if (!line.spans.empty() && line.spans.back().format == format) {
        line.spans.back().text.append(text);
    } else {
        line.spans.push_back({std::string(text), format, {}});
    }
}

std::size_t closing(std::string_view text, std::string_view token, std::size_t start, bool code) {
    auto position = text.find(token, start);
    while (position != std::string_view::npos) {
        if (position > start && (code || (!space(text[position - 1]) && text[position - 1] != '\\')))
            return position;
        position = text.find(token, position + token.size());
    }
    return std::string_view::npos;
}

void inline_text(MarkdownLine& line, std::string_view text, std::size_t& formats) {
    for (std::size_t i = 0; i < text.size();) {
        if (formats >= format_limit) {
            append(line, text.substr(i));
            return;
        }
        if (text[i] == '\\' && i + 1 < text.size() && punctuation(text[i + 1])) {
            append(line, text.substr(i + 1, 1));
            i += 2;
            continue;
        }
        const auto rest = text.substr(i, std::min(inline_limit, text.size() - i));
        if (rest.starts_with("[") && (i == 0 || text[i - 1] != '!')) {
            const auto middle = rest.find("](");
            const auto end = middle == std::string_view::npos ? middle : rest.find(')', middle + 2);
            if (middle != std::string_view::npos && end != std::string_view::npos && middle > 1) {
                const auto label = rest.substr(1, middle - 1);
                const auto destination = rest.substr(middle + 2, end - middle - 2);
                if (web_link(destination)) {
                    // The host decides whether to open it; the renderer only reports the click.
                    line.spans.push_back({std::string(label), md_link, std::string(destination)});
                } else {
                    // Other schemes stay inert, with the address visible.
                    append(line, label);
                    append(line, " (");
                    append(line, destination);
                    append(line, ")");
                }
                ++formats;
                i += end + 1;
                continue;
            }
        }
        std::string_view token;
        unsigned format = md_plain;
        if (rest.starts_with("`")) {
            const auto run = rest.find_first_not_of('`');
            if (run != std::string_view::npos && run <= 3) {
                token = rest.substr(0, run);
                format = md_code;
            }
        } else if (rest.starts_with("*") || rest.starts_with("_")) {
            const bool underscore = rest.front() == '_';
            const bool in_word = underscore && i > 0 && std::isalnum(static_cast<unsigned char>(text[i - 1]));
            if (!in_word) {
                const auto marker = rest.front();
                const auto run = rest.find_first_not_of(marker);
                if (run != std::string_view::npos && run <= 3 && !space(rest[run])) {
                    token = rest.substr(0, run);
                    format = run == 3 ? md_bold | md_italic : (run == 2 ? md_bold : md_italic);
                }
            }
        }
        if (!token.empty()) {
            const auto end = closing(rest, token, token.size(), format == md_code);
            if (end != std::string_view::npos) {
                append(line, rest.substr(token.size(), end - token.size()), format);
                ++formats;
                i += end + token.size();
                continue;
            }
        }
        // Copy complete runs of ordinary text together. ASCII punctuation is
        // the only possible opening marker, including backslash escapes.
        const auto next = text.find_first_of("\\[`*_", i + 1);
        const auto end = next == std::string_view::npos ? text.size() : next;
        append(line, text.substr(i, end - i));
        i = end;
    }
}

std::string_view trim_leading(std::string_view line) {
    std::size_t count = 0;
    while (count < line.size() && count < 3 && line[count] == ' ') ++count;
    return line.substr(count);
}

bool whitespace_only(std::string_view text) {
    return std::all_of(text.begin(), text.end(), space);
}

} // namespace

std::vector<MarkdownLine> parse_markdown(std::string_view source) {
    std::vector<MarkdownLine> lines;
    std::size_t formats = 0;
    char fence = 0;
    std::size_t fence_length = 0;
    for (std::size_t begin = 0; begin <= source.size();) {
        const auto end = source.find_first_of("\r\n", begin);
        const auto length = end == std::string_view::npos ? source.size() - begin : end - begin;
        auto raw = source.substr(begin, length);
        begin = end == std::string_view::npos ? source.size() + 1 : end + 1;
        if (end != std::string_view::npos && source[end] == '\r' && begin < source.size() && source[begin] == '\n') ++begin;
        auto content = trim_leading(raw);
        const char marker = content.empty() ? 0 : content.front();
        if (marker == '`' || marker == '~') {
            const auto first_other = content.find_first_not_of(marker);
            const auto run = first_other == std::string_view::npos ? content.size() : first_other;
            if (run >= 3) {
                if (!fence) {
                    fence = marker;
                    fence_length = run;
                    continue;
                }
                if (fence == marker && run >= fence_length && whitespace_only(content.substr(run))) {
                    fence = 0;
                    continue;
                }
            }
        }
        auto& line = lines.emplace_back();
        if (fence) {
            line.code = true;
            append(line, raw, md_code);
            continue;
        }
        // Block markers are interpreted only on a single physical line.
        if (content.starts_with("#")) {
            const auto count = content.find_first_not_of('#');
            if (count <= 6 && count < content.size() && space(content[count])) {
                line.heading = static_cast<int>(count);
                content.remove_prefix(count + 1);
                inline_text(line, content, formats);
                continue;
            }
        }
        if (content.starts_with(">") && (content.size() == 1 || space(content[1]))) {
            line.quote = true;
            content.remove_prefix(content.size() == 1 ? 1 : 2);
            inline_text(line, content, formats);
        } else if (content.size() > 1 && (marker == '-' || marker == '+' || marker == '*') && space(content[1])) {
            append(line, "• ");
            inline_text(line, content.substr(2), formats);
        } else {
            inline_text(line, raw, formats);
        }
    }
    if (formats >= format_limit) {
        append(lines.emplace_back(), "[Inline Markdown formatting limit reached]");
    }
    return lines;
}

} // namespace openui::wx::detail
