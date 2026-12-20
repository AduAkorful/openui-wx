#include "theme/typography.hpp"

#include <cmath>

namespace openui::wx::detail {

std::string type_markup(TypeStyle style, const wxFont& body, std::string_view markup) {
    static constexpr double scale[] = {12.0 / 16, 14.0 / 16, 1.0, 18.0 / 16};
    // Pango sizes count 1024ths of a point.
    constexpr double pango_scale = 1024;
    const auto size = std::lround(body.GetFractionalPointSize() * scale[static_cast<int>(style.size)] * pango_scale);
    std::string result = "<span size=\"" + std::to_string(size) + "\" line_height=\"1.5\"";
    // Upstream's heavy styles are a medium weight, between the face's semibold and bold.
    if (style.heavy) result += " weight=\"560\"";
    if (style.numeric) result += " font_features=\"tnum\"";
    result += ">";
    result += markup;
    result += "</span>";
    return result;
}

} // namespace openui::wx::detail
