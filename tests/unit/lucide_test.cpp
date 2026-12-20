#include "theme/lucide.hpp"
#include "theme/svg_path.hpp"

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <iterator>
#include <string>
#include <string_view>

using namespace openui::wx::detail;

namespace {

// The generated table, read directly so every icon in it can be parsed.
struct LucideName {
    std::string_view name;
    std::uint16_t shape;
};
#include "theme/lucide_icons.inc"

void check(bool condition, const std::string& message) {
    if (!condition) {
        std::cerr << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}

bool near(PathPoint point, double x, double y) { return std::abs(point.x - x) < 1e-6 && std::abs(point.y - y) < 1e-6; }

std::vector<PathStep> path(std::string_view data) {
    auto steps = parse_svg_path(data);
    check(steps.has_value(), "path did not parse: " + std::string(data));
    return *steps;
}

PathPoint end_of(const PathStep& step) { return step.op == PathOp::cubic ? step.points[2] : step.points[0]; }

void parses_path_data() {
    // Numbers run together as SVG allows, and pairs after a move are lines.
    auto steps = path("M1 2 3 4l.5.5-1-1");
    check(steps.size() == 4 && steps[0].op == PathOp::move && steps[1].op == PathOp::line
              && near(steps[1].points[0], 3, 4) && near(steps[2].points[0], 3.5, 4.5)
              && near(steps[3].points[0], 2.5, 3.5),
          "implicit lines or run-together numbers were misread");
    steps = path("m14 12 4 4 4-4");
    check(steps.size() == 3 && near(steps[1].points[0], 18, 16) && near(steps[2].points[0], 22, 12),
          "relative lines after a relative move were misread");
    steps = path("M2 2H10V8h-4v-2zm1 1h1");
    check(near(steps[1].points[0], 10, 2) && near(steps[2].points[0], 10, 8) && near(steps[3].points[0], 6, 8)
              && near(steps[4].points[0], 6, 6) && steps[5].op == PathOp::close && near(steps[6].points[0], 3, 3)
              && near(steps[7].points[0], 4, 3),
          "horizontal, vertical or close and move from the subpath's start were misread");
    steps = path("M0 0C1 2 3 4 5 6S9 10 11 12");
    check(steps[2].op == PathOp::cubic && near(steps[2].points[0], 7, 8) && near(steps[2].points[2], 11, 12),
          "a smooth cubic did not reflect the last control");
    steps = path("M0 0Q3 6 6 0T12 0");
    check(near(steps[1].points[0], 2, 4) && near(steps[1].points[1], 4, 4) && near(steps[1].points[2], 6, 0)
              && near(steps[2].points[0], 8, -4) && near(steps[2].points[2], 12, 0),
          "a quadratic or its smooth follower was not raised to a cubic");
    // A half turn clockwise on screen, over the top: two quarter cubics through (5, -5).
    steps = path("M0 0A5 5 0 0 1 10 0");
    check(steps.size() == 3 && near(end_of(steps[1]), 5, -5) && near(end_of(steps[2]), 10, 0),
          "an arc did not pass through its top or end where asked");
    // Flags run into the coordinates after them, as in "0 014 0".
    steps = path("M0 0a2 2 0 014 0");
    check(near(end_of(steps.back()), 4, 0) && std::abs(steps[1].points[2].y + 2) < 1e-6,
          "compact arc flags were misread");
    // Radii too small to reach the end grow until they do.
    steps = path("M0 0A1 1 0 0 0 10 0");
    check(near(end_of(steps.back()), 10, 0) && std::abs(end_of(steps[1]).y - 5) < 1e-6, "short arc radii did not grow");
    for (const auto bad : {"L1 2", "M1", "M0 0X1", "M0 0 Z 1 2", "", "M0 0A1 1 0 2 0 3 3", "M1e 2"}) {
        check(!parse_svg_path(bad), "malformed path data parsed: " + std::string(bad));
    }
}

void parses_shapes() {
    auto shapes =
        parse_icon_shapes("c 12 12 10;Fc 1 1 .5;r 0 0 10 10 2 2;r 3 3 4 4 0 0;l 1 2 3 4;y 1,2 3,4 5,6;g 1 2 3 4 5 6");
    check(shapes.has_value() && shapes->size() == 7, "icon elements did not parse");
    const auto& all = *shapes;
    check(all[0].steps.size() == 6 && !all[0].filled && near(all[0].steps[0].points[0], 22, 12)
              && near(all[0].steps[1].points[2], 12, 22),
          "a circle is not four quarter curves from its rightmost point");
    check(all[1].filled, "a filled circle was not marked");
    check(all[2].steps.size() == 10 && near(all[2].steps[0].points[0], 2, 0), "a rounded rectangle lost its corners");
    check(all[3].steps.size() == 6, "a square-cornered rectangle drew corners");
    check(all[4].steps.size() == 2 && all[5].steps.size() == 3 && all[6].steps.size() == 4
              && all[6].steps.back().op == PathOp::close,
          "lines, polylines or polygons were misread");
    for (const auto bad : {"q 1 2", "c 1 2", "y 1 2 3", "p", "p L1 1", "c 1 2 3;;c 1 1 1"}) {
        check(!parse_icon_shapes(bad), "malformed icon parsed: " + std::string(bad));
    }
    for (std::size_t index = 0; index < std::size(lucide_shapes); ++index) {
        const auto parsed = parse_icon_shapes(lucide_shapes[index]);
        check(parsed && !parsed->empty(), "Lucide icon " + std::to_string(index) + " did not parse");
    }
}

void resolves_names_as_upstream() {
    const auto same = [](std::string_view a, std::string_view b) {
        const auto first = lucide_icon(a);
        const auto second = lucide_icon(b);
        return first && second && *first == *second;
    };
    check(lucide_name_count() == std::size(lucide_names) && lucide_icons_version() == "0.575.0",
          "the table is not lucide-react 0.575.0's");
    // Lucide renamed check-circle to circle-check-big, and check-circle-2 to circle-check.
    check(same("check-circle", "circle-check-big") && same("check-circle-2", "circle-check")
              && !same("check-circle", "circle-check") && same("CheckCircle", "circle-check-big")
              && same("Check-Circle", "circle-check-big") && same("check_circle", "circle-check-big")
              && same(" check circle ", "circle-check-big"),
          "aliases, PascalCase, underscores or spaces did not resolve");
    check(same("dollar-circle-sign", "circle-dollar-sign"), "another order of an icon's words did not resolve");
    // Where two icons share their words, the exact name wins, and otherwise the later one.
    check(!same("arrow-down-up", "arrow-up-down") && same("up-arrow-down", "arrow-up-down"),
          "names sharing their words did not resolve as upstream's map");
    check(same("user-minus-9", "user-minus") && same("sparkles-extra-shiny", "sparkles"),
          "unknown trailing words did not fall back to the leading ones");
    check(lucide_name_candidates("Grid2x2") == std::vector<std::string>{"grid-2x-2", "grid-2x2", "grid-2-x-2"}
              && lucide_name_candidates("ArrowUp10") == std::vector<std::string>{"arrow-up-10", "arrow-up-1-0"}
              && lucide_name_candidates("HTMLEditor") == std::vector<std::string>{"html-editor"},
          "kebab candidates differ from upstream's");
    check(same("Grid2x2", "grid-2x2") && same("ArrowUp10", "arrow-up-1-0"), "dimension or digit names did not resolve");
    check(!lucide_icon("no-such-icon") && !lucide_icon("") && !lucide_icon(std::string(300, 'a')),
          "an unknown, empty or overlong name found an icon");
    check(lucide_fallback_name(" Finance ") == "dollar-sign" && lucide_fallback_name("") == "circle-dot"
              && lucide_fallback_name("unheard-of") == "circle-dot",
          "category fallbacks differ from upstream's");
    for (const auto category :
         {"accessibility",  "account",       "animals",       "arrows",   "brands",         "buildings",
          "charts",         "communication", "connectivity",  "cursors",  "design",         "development",
          "devices",        "emoji",         "files",         "finance",  "food-beverage",  "gaming",
          "home",           "layout",        "mail",          "math",     "medical",        "multimedia",
          "nature",         "navigation",    "notifications", "people",   "photography",    "science",
          "seasons",        "security",      "shapes",        "shopping", "social",         "sports",
          "sustainability", "text",          "time",          "tools",    "transportation", "travel",
          "weather",        "none"}) {
        check(lucide_icon(lucide_fallback_name(category)).has_value(),
              "the fallback for " + std::string(category) + " is not an icon");
    }
}

} // namespace

int main() {
    parses_path_data();
    parses_shapes();
    resolves_names_as_upstream();
    return EXIT_SUCCESS;
}
