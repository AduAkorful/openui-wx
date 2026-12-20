#include "markdown/highlight.hpp"

#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <string>
#include <string_view>

using namespace openui::wx::detail;

namespace {

struct Legend {
    char letter;
    std::uint32_t colour;
};

constexpr Legend legend[] = {
#define HIGHLIGHT_LEGEND
#include "highlight_cases.inc"
#undef HIGHLIGHT_LEGEND
};

struct Case {
    const char* language;
    const char* code;
    const char* dark;  // Prism's colour per byte under vscDarkPlus, as legend letters
    const char* light; // and under oneLight
};

constexpr Case cases[] = {
#include "highlight_cases.inc"
};

char letter(std::uint32_t colour) {
    for (const auto& entry : legend)
        if (entry.colour == colour) return entry.letter;
    return '?';
}

// The share of visible bytes coloured as Prism colours them must stay at least this high in
// every sample; whitespace is not drawn, so it does not count.
constexpr double required = 0.95;

int failures = 0;

void compare(const Case& sample, const CodeTheme& theme, std::string_view expected, const char* name) {
    const std::string_view code = sample.code;
    std::string actual(code.size(), '?');
    std::size_t covered = 0;
    for (const auto& run : highlight_code(code, sample.language)) {
        if (run.start != covered) {
            std::cerr << sample.language << ": runs leave a gap at " << covered << '\n';
            ++failures;
            return;
        }
        for (std::size_t i = 0; i < run.length; ++i)
            actual[run.start + i] = letter(code_colour(theme, run.token, sample.language));
        covered += run.length;
    }
    if (covered != code.size()) {
        std::cerr << sample.language << ": runs cover " << covered << " of " << code.size() << " bytes\n";
        ++failures;
        return;
    }
    std::size_t visible = 0, agree = 0;
    std::string marks;
    for (std::size_t i = 0; i < code.size(); ++i) {
        const bool shown = code[i] != ' ' && code[i] != '\n' && code[i] != '\t';
        visible += shown;
        agree += shown && actual[i] == expected[i];
        marks += code[i] == '\n' ? '\n' : shown && actual[i] != expected[i] ? '^' : ' ';
    }
    const double share = visible ? static_cast<double>(agree) / static_cast<double>(visible) : 1.0;
    if (share < required || std::getenv("HIGHLIGHT_VERBOSE")) {
        std::cerr << sample.language << " (" << name << "): " << agree << " of " << visible << " visible bytes agree\n";
        for (std::size_t start = 0; start <= code.size();) {
            const auto stop = std::min(code.find('\n', start), code.size());
            std::cerr << "  " << code.substr(start, stop - start) << "\n  " << expected.substr(start, stop - start)
                      << "  prism\n  " << std::string_view(actual).substr(start, stop - start) << "  ours\n";
            start = stop + 1;
        }
        if (share < required) ++failures;
    }
}

} // namespace

int main() {
    for (const auto& sample : cases) {
        compare(sample, code_theme_dark(), sample.dark, "vscDarkPlus");
        compare(sample, code_theme_light(), sample.light, "oneLight");
    }
    // Code in a language Prism does not know stays one plain run, as upstream leaves it.
    const auto plain = highlight_code("int x = 1;", "text");
    if (plain.size() != 1 || plain[0].token != CodeToken::plain || plain[0].length != 10) {
        std::cerr << "unknown languages stay plain\n";
        ++failures;
    }
    if (!known_language("JS") || !known_language("tsx") || known_language("") || known_language("text")) {
        std::cerr << "language names and aliases resolve case-insensitively\n";
        ++failures;
    }
    // An unterminated string, comment or tag runs to the end without reading past it.
    for (const auto* language : {"javascript", "python", "css", "html", "bash", "sql", "yaml", "json", "rust", "cpp"}) {
        for (const std::string_view code :
             {"\"open", "/* open", "'''open", "<a href=\"x", "`a ${b", "${", "#[x", "@media (", "'"}) {
            std::size_t covered = 0;
            for (const auto& run : highlight_code(code, language)) {
                if (run.start != covered) break;
                covered += run.length;
            }
            if (covered != code.size()) {
                std::cerr << language << ": unterminated \"" << code << "\" is not covered exactly\n";
                ++failures;
            }
        }
    }
    // Any text at all, in every language, ends and gives contiguous runs covering it exactly.
    std::uint32_t seed = 12345;
    constexpr std::string_view alphabet = "ab_Z09 .,;:{}[]()<>/\\*+-=!?#@$&|^~%'\"`\n\t";
    for (const auto* language :
         {"javascript", "typescript", "python", "json",   "bash",  "css", "html", "c",   "cpp",  "csharp",
          "java",       "go",         "rust",   "kotlin", "swift", "php", "ruby", "sql", "yaml", "diff"}) {
        for (int round = 0; round < 300; ++round) {
            std::string code;
            for (int i = 0, n = static_cast<int>(seed % 40); i < n; ++i) {
                seed = seed * 1664525u + 1013904223u;
                code += alphabet[(seed >> 16) % alphabet.size()];
            }
            seed = seed * 1664525u + 1013904223u;
            std::size_t covered = 0;
            bool contiguous = true;
            for (const auto& run : highlight_code(code, language)) {
                contiguous = contiguous && run.start == covered && run.length > 0;
                covered += run.length;
            }
            if (!contiguous || covered != code.size()) {
                std::cerr << language << ": runs do not tile \"" << code << "\"\n";
                ++failures;
                break;
            }
        }
    }
    return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
