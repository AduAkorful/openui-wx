#pragma once

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace openui::wx::detail {

// The line through a chart series. Natural is upstream's default, d3's monotone-x curve,
// which never overshoots its points; step changes value halfway between points.
enum class ChartCurve { natural, linear, step };

struct CurvePoint {
    double x = 0;
    double y = 0;
};

// One drawing command: a move or straight line to `to`, or a cubic Bézier through the two
// control points to `to`.
struct CurveCommand {
    enum class Kind { move, line, cubic };
    Kind kind = Kind::move;
    CurvePoint first;
    CurvePoint second;
    CurvePoint to;
};

namespace curve_detail {

inline double sign(double value) { return value < 0 ? -1 : 1; }

// d3's three-point slope, the Steffen method's harmonic bound. A zero step yields a signed
// zero, as in d3, so a repeated x keeps the direction of travel.
inline double slope3(double x0, double y0, double x1, double y1, double x2, double y2) {
    const double h0 = x1 - x0;
    const double h1 = x2 - x1;
    const double s0 = (y1 - y0) / (h0 != 0 ? h0 : (h1 < 0 ? -0.0 : 0.0));
    const double s1 = (y2 - y1) / (h1 != 0 ? h1 : (h0 < 0 ? -0.0 : 0.0));
    const double p = (s0 * h1 + s1 * h0) / (h0 + h1);
    const double slope = (sign(s0) + sign(s1)) * std::min({std::abs(s0), std::abs(s1), 0.5 * std::abs(p)});
    return std::isnan(slope) || std::isnan(s0) || std::isnan(s1) || std::isnan(p) ? 0 : slope;
}

// d3's one-sided slope at an end of the curve.
inline double slope2(double x0, double y0, double x1, double y1, double tangent) {
    const double h = x1 - x0;
    return h != 0 ? (3 * (y1 - y0) / h - tangent) / 2 : tangent;
}

} // namespace curve_detail

// Traces one unbroken run of points, as d3-shape's line generator does with upstream's curves.
inline std::vector<CurveCommand> trace_curve(const std::vector<CurvePoint>& points, ChartCurve curve) {
    using Kind = CurveCommand::Kind;
    std::vector<CurveCommand> commands;
    if (points.empty()) return commands;
    commands.push_back({Kind::move, {}, {}, points.front()});
    if (curve == ChartCurve::linear) {
        for (std::size_t index = 1; index < points.size(); ++index) commands.push_back({Kind::line, {}, {}, points[index]});
        return commands;
    }
    if (curve == ChartCurve::step) {
        for (std::size_t index = 1; index < points.size(); ++index) {
            const auto& before = points[index - 1];
            const auto& after = points[index];
            const double middle = (before.x + after.x) / 2;
            commands.push_back({Kind::line, {}, {}, {middle, before.y}});
            commands.push_back({Kind::line, {}, {}, {middle, after.y}});
        }
        if (points.size() > 1) commands.push_back({Kind::line, {}, {}, points.back()});
        return commands;
    }

    // A port of d3's curveMonotoneX state machine: each segment is a cubic Hermite spline
    // whose tangents are bounded so the curve stays monotone between its points.
    constexpr double nan = std::numeric_limits<double>::quiet_NaN();
    double x0 = nan, y0 = nan, x1 = points.front().x, y1 = points.front().y, t0 = nan;
    int seen = 1;
    const auto hermite = [&](double from_tangent, double to_tangent) {
        const double third = (x1 - x0) / 3;
        commands.push_back({Kind::cubic, {x0 + third, y0 + third * from_tangent},
                            {x1 - third, y1 - third * to_tangent}, {x1, y1}});
    };
    for (std::size_t index = 1; index < points.size(); ++index) {
        const double x = points[index].x;
        const double y = points[index].y;
        if (x == x1 && y == y1) continue;
        double t1 = nan;
        if (seen == 2) {
            t1 = curve_detail::slope3(x0, y0, x1, y1, x, y);
            hermite(curve_detail::slope2(x0, y0, x1, y1, t1), t1);
        } else if (seen > 2) {
            t1 = curve_detail::slope3(x0, y0, x1, y1, x, y);
            hermite(t0, t1);
        }
        ++seen;
        x0 = x1;
        x1 = x;
        y0 = y1;
        y1 = y;
        t0 = t1;
    }
    if (seen == 2) commands.push_back({Kind::line, {}, {}, {x1, y1}});
    if (seen > 2) hermite(t0, curve_detail::slope2(x0, y0, x1, y1, t0));
    return commands;
}

} // namespace openui::wx::detail
