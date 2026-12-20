#pragma once

#include <array>
#include <optional>
#include <string_view>
#include <vector>

namespace openui::wx::detail {

// One step of an outline: a move, a straight line, a cubic curve or a close. Every SVG shape,
// arc and quadratic curve reduces to these, which any graphics path can draw.
enum class PathOp { move, line, cubic, close };

struct PathPoint {
    double x = 0;
    double y = 0;
};

struct PathStep {
    PathOp op = PathOp::move;
    // A move or line uses the first point; a cubic its two controls, then its end.
    std::array<PathPoint, 3> points{};
};

// One SVG element as steps, and whether it is filled as well as stroked.
struct PathShape {
    std::vector<PathStep> steps;
    bool filled = false;
};

// Parses SVG path data, every command of it, absolute and relative. Malformed data yields
// nothing rather than a partial outline.
std::optional<std::vector<PathStep>> parse_svg_path(std::string_view data);

// Parses an icon in the form tools/icons/generate_lucide.py writes: elements separated by
// ';', each a letter for a path, circle, ellipse, rectangle, line, polyline or polygon,
// marked 'F' first when it is filled, and its numbers.
std::optional<std::vector<PathShape>> parse_icon_shapes(std::string_view encoded);

} // namespace openui::wx::detail
