#pragma once

#include "charts/curve.hpp"

#include <wx/colour.h>
#include <wx/string.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace openui::wx::detail {

// One line of a chart tooltip: a colour swatch, a series or field name and its value.
struct TooltipItem {
    wxString name;
    wxString value;
    wxColour colour;
};

// What one hovered or focused part of a chart shows: a heading and its items, as upstream's
// chart tooltip does.
struct ChartTip {
    wxString label;
    std::vector<TooltipItem> items;
};

// A part of a chart that answers the pointer and arrow keys: a category's band, a slice or a
// point. The pointer is on it when it is inside `shape`, or, for a point, within `reach` of
// `anchor`. The tooltip of a focused part sits at `anchor`, beside it or, for a segmented bar
// as upstream places it, above it.
struct ChartTarget {
    std::vector<CurvePoint> shape;
    CurvePoint anchor;
    double reach = 0;
    bool above = false;
    ChartTip tip;
};

// Whether a point is inside a polygon, by the even-odd rule.
inline bool contains(const std::vector<CurvePoint>& polygon, CurvePoint point) {
    bool inside = false;
    for (std::size_t index = 0, previous = polygon.size() - 1; index < polygon.size(); previous = index++) {
        const auto& a = polygon[index];
        const auto& b = polygon[previous];
        if ((a.y > point.y) != (b.y > point.y)
            && point.x < (b.x - a.x) * (point.y - a.y) / (b.y - a.y) + a.x) {
            inside = !inside;
        }
    }
    return !polygon.empty() && inside;
}

// The target under the pointer. Areas come first; among points, the nearest one in reach.
inline std::optional<std::size_t> hit_target(const std::vector<ChartTarget>& targets, CurvePoint pointer) {
    std::optional<std::size_t> nearest;
    double best = 0;
    for (std::size_t index = 0; index < targets.size(); ++index) {
        const auto& target = targets[index];
        if (!target.shape.empty()) {
            if (contains(target.shape, pointer)) return index;
            continue;
        }
        const double distance = std::hypot(target.anchor.x - pointer.x, target.anchor.y - pointer.y);
        if (distance <= target.reach && (!nearest || distance < best)) {
            nearest = index;
            best = distance;
        }
    }
    return nearest;
}

namespace chart_format_detail {

// Digits with a comma between each group of three, as en-US writes them.
inline wxString grouped(const wxString& digits) {
    wxString result;
    const auto length = digits.length();
    for (std::size_t index = 0; index < length; ++index) {
        if (index > 0 && (length - index) % 3 == 0) result += ',';
        result += digits[index];
    }
    return result;
}

} // namespace chart_format_detail

// A tooltip value, as upstream's tooltipNumberFormatter writes it: in full below 100,000,
// with up to three decimals and grouped thousands, and above that shortened with K, M, B or
// T to one decimal, rounded down. A value that rounds to zero is written without a sign.
inline wxString tooltip_number(double value) {
    if (!std::isfinite(value)) return value > 0 ? "∞" : (value < 0 ? "-∞" : "No data");
    const bool negative = value < 0;
    const double size = std::abs(value);
    wxString text;
    if (size < 100000) {
        auto fixed = wxString::FromCDouble(size, 3);
        wxString whole = fixed.BeforeFirst('.');
        wxString fraction = fixed.AfterFirst('.');
        while (!fraction.empty() && fraction.Last() == '0') fraction.RemoveLast();
        text = chart_format_detail::grouped(whole) + (fraction.empty() ? wxString() : "." + fraction);
    } else {
        static constexpr const char* units[] = {"", "K", "M", "B", "T"};
        std::size_t unit = 0;
        double scaled = size;
        while (scaled >= 1000 && unit < std::size(units) - 1) {
            scaled /= 1000;
            ++unit;
        }
        const double shown = std::floor(scaled * 10) / 10;
        text = (shown == std::floor(shown) ? wxString::FromCDouble(shown, 0) : wxString::FromCDouble(shown, 1))
             + units[unit];
    }
    return negative && text != "0" ? "-" + text : text;
}

// A number as JavaScript's String(value) writes it: the fewest digits that read back as it,
// written out in full from 1e-6 up to 1e21 and with an exponent outside that.
inline wxString shortest_number(double value) {
    if (value == 0) return "0";
    if (!std::isfinite(value)) return std::isnan(value) ? "NaN" : value > 0 ? "Infinity" : "-Infinity";
    char buffer[40];
    const auto end = std::to_chars(buffer, buffer + sizeof buffer, std::abs(value), std::chars_format::scientific).ptr;
    const std::string text(buffer, end);
    const auto mark = text.find('e');
    std::string digits = text.substr(0, mark);
    digits.erase(std::remove(digits.begin(), digits.end(), '.'), digits.end());
    // The value is 0.digits times ten to the point.
    const int point = std::stoi(text.substr(mark + 1)) + 1;
    const int length = static_cast<int>(digits.size());
    std::string written;
    if (length <= point && point <= 21) {
        written = digits + std::string(static_cast<std::size_t>(point - length), '0');
    } else if (0 < point && point <= 21) {
        written = digits.substr(0, static_cast<std::size_t>(point)) + "." + digits.substr(static_cast<std::size_t>(point));
    } else if (-6 < point && point <= 0) {
        written = "0." + std::string(static_cast<std::size_t>(-point), '0') + digits;
    } else {
        const int exponent = point - 1;
        written = digits.substr(0, 1) + (length > 1 ? "." + digits.substr(1) : "") + "e"
                + (exponent < 0 ? "-" : "+") + std::to_string(std::abs(exponent));
    }
    return wxString::FromAscii((value < 0 ? "-" + written : written).c_str());
}

// JavaScript's Number.prototype.toFixed: digits after the point, an exact half taken away from
// zero where printf would take it to the even digit, no sign on zero, and from 1e21 up the
// value as String writes it.
inline wxString js_fixed(double value, int digits) {
    if (value == 0) value = 0;
    if (!(std::abs(value) < 1e21)) return shortest_number(value);
    // A half at this many digits is x = (n + 1/2) / 10^digits, which holds exactly when
    // x * 2^(digits + 1) is an odd whole number, as 5^digits is odd.
    const double doubled = std::ldexp(std::abs(value), digits + 1);
    if (std::floor(doubled) == doubled && std::fmod(doubled, 2) == 1) {
        value = std::nextafter(value, value < 0 ? -HUGE_VAL : HUGE_VAL);
    }
    return wxString::FromCDouble(value, digits);
}

// Upstream's numberTickFormatter, for axis captions: from 1,000 up shortened with K, M, B or T,
// to one decimal below ten of a unit; below that, whole numbers as they are and others to two
// decimals. Captions never fall into exponent notation.
inline wxString tick_number(double value) {
    if (!std::isfinite(value)) return tooltip_number(value);
    const double size = std::abs(value);
    static constexpr std::pair<double, const char*> units[] = {{1e12, "T"}, {1e9, "B"}, {1e6, "M"}, {1e3, "K"}};
    for (const auto& [unit, suffix] : units) {
        if (size >= unit) return js_fixed(value / unit, size >= 10 * unit ? 0 : 1) + suffix;
    }
    return js_fixed(value, value == std::trunc(value) ? 0 : 2);
}

// A share of a whole to one decimal, as upstream writes a slice's percentage.
inline wxString tooltip_percentage(double value, double total) {
    return total == 0 ? wxString("0%") : wxString::FromCDouble(value / total * 100, 1) + "%";
}

// The tooltip's text in one line, as a screen reader reads a focused part of the chart. A
// slice's tooltip names it twice, as heading and item, so it is read once.
inline wxString spoken(const ChartTip& tip) {
    if (tip.items.size() == 1 && tip.items.front().name == tip.label) return tip.label + ": " + tip.items.front().value;
    wxString text = tip.label;
    for (const auto& item : tip.items) {
        text += (text.empty() ? "" : ", ") + item.name + ": " + item.value;
    }
    return text;
}

} // namespace openui::wx::detail
