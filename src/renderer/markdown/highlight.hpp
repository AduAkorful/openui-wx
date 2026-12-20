#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

namespace openui::wx::detail {

// The token kinds upstream's Prism themes colour. Several Prism classes share one kind where
// both themes give them the same colour.
enum class CodeToken : unsigned char {
    plain,
    comment,
    string,
    number,
    keyword,
    control, // control-flow and module keywords, which vscDarkPlus colours apart
    function,
    class_name,
    property,
    variable,
    constant,
    builtin,
    boolean,
    operator_,
    punctuation,
    tag,
    attr_name,
    attr_value,
    selector,
    atrule, // a CSS at-rule's prelude, and a YAML key
    important,
    entity,
    regex,
    inserted,
    deleted,
    symbol,             // a Rust lifetime
    unit,               // a CSS length unit
    interpolation,      // an expression interpolated into a string
    interpolation_mark, // the `${` and `}` around one
    count
};

struct CodeRun {
    std::size_t start = 0;
    std::size_t length = 0;
    CodeToken token = CodeToken::plain;
};

// Runs covering `code` from start to end, in order. A language Prism does not know, or none,
// gives one plain run, as upstream then leaves the code unhighlighted.
std::vector<CodeRun> highlight_code(std::string_view code, std::string_view language);

// Whether `language` names one the highlighter knows, by Prism's names and aliases.
bool known_language(std::string_view language);

struct CodeTheme {
    std::uint32_t background = 0;
    std::uint32_t text = 0;   // text outside any token
    std::uint32_t script = 0; // text outside tokens in JavaScript and TypeScript
    std::uint32_t style = 0;  // text outside tokens in CSS
    // Each kind's colour, or `inherit` for the colour of the text around it.
    std::array<std::uint32_t, static_cast<std::size_t>(CodeToken::count)> tokens{};
    unsigned italic = 0; // bit per token kind drawn in italics
    static constexpr std::uint32_t inherit = 0xff000000;
};

// react-syntax-highlighter's vscDarkPlus and oneLight, the themes upstream's code uses.
const CodeTheme& code_theme_dark();
const CodeTheme& code_theme_light();

// The 0xRRGGBB colour a token kind takes in `language` under `theme`.
std::uint32_t code_colour(const CodeTheme& theme, CodeToken token, std::string_view language);

} // namespace openui::wx::detail
