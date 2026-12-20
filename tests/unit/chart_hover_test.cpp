#include "charts/chart_hover.hpp"
#include "charts/curve.hpp"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

using openui::wx::detail::ChartCurve;
using openui::wx::detail::ChartTarget;
using openui::wx::detail::CurveCommand;
using openui::wx::detail::CurvePoint;
using openui::wx::detail::hit_target;
using openui::wx::detail::spoken;
using openui::wx::detail::tick_number;
using openui::wx::detail::tooltip_number;
using openui::wx::detail::tooltip_percentage;
using openui::wx::detail::trace_curve;

namespace {

void check(bool condition, const std::string& message) {
    if (!condition) {
        std::cerr << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}

// Writes commands as d3-path writes them by default, to three decimals without trailing zeros.
std::string path(const std::vector<CurveCommand>& commands) {
    const auto number = [](double value) {
        auto text = std::to_string(std::round(value * 1000) / 1000);
        text.erase(text.find_last_not_of('0') + 1);
        if (text.back() == '.') text.pop_back();
        return text == "-0" ? std::string("0") : text;
    };
    const auto point = [&](CurvePoint value) { return number(value.x) + "," + number(value.y); };
    std::string result;
    for (const auto& command : commands) {
        switch (command.kind) {
        case CurveCommand::Kind::move: result += "M" + point(command.to); break;
        case CurveCommand::Kind::line: result += "L" + point(command.to); break;
        case CurveCommand::Kind::cubic:
            result += "C" + point(command.first) + "," + point(command.second) + "," + point(command.to);
            break;
        }
    }
    return result;
}

void expect_path(const std::vector<CurvePoint>& points, ChartCurve curve, const std::string& expected) {
    const auto actual = path(trace_curve(points, curve));
    check(actual == expected, "curve was " + actual + ", expected " + expected);
}

} // namespace

int main() {
    // Expected paths are d3-shape 3's output for upstream's curves.
    const std::vector<CurvePoint> rising{{0, 10}, {10, 30}, {20, 25}, {30, 40}, {40, 40}};
    expect_path(rising, ChartCurve::natural,
                "M0,10C3.333,20,6.667,30,10,30C13.333,30,16.667,25,20,25C23.333,25,26.667,40,30,40"
                "C33.333,40,36.667,40,40,40");
    expect_path(rising, ChartCurve::step, "M0,10L5,10L5,30L15,30L15,25L25,25L25,40L35,40L35,40L40,40");
    expect_path(rising, ChartCurve::linear, "M0,10L10,30L20,25L30,40L40,40");
    expect_path({{0, 5}, {50, -5}}, ChartCurve::natural, "M0,5L50,-5");
    expect_path({{0, 5}, {50, -5}}, ChartCurve::step, "M0,5L25,5L25,-5L50,-5");
    expect_path({{0, 0}, {10, 20}, {20, 20}, {30, 0}}, ChartCurve::natural,
                "M0,0C3.333,10,6.667,20,10,20C13.333,20,16.667,20,20,20C23.333,20,26.667,10,30,0");
    expect_path({{3, 4}}, ChartCurve::natural, "M3,4");
    expect_path({}, ChartCurve::natural, "");
    // A repeated point is skipped, as d3 does.
    expect_path({{0, 0}, {0, 0}, {10, 10}}, ChartCurve::natural, "M0,0L10,10");

    // Numbers as upstream's tooltipNumberFormatter writes them in en-US.
    check(tooltip_number(0) == "0" && tooltip_number(7) == "7", "small whole numbers changed");
    check(tick_number(5.5) == "5.5" && tick_number(-0.0) == "0" && tick_number(999) == "999",
          "small axis captions changed");
    check(tick_number(1000) == "1.0K" && tick_number(1200) == "1.2K" && tick_number(22000) == "22K",
          "thousands are not shortened as upstream's axis does");
    check(tick_number(-3.4e6) == "-3.4M" && tick_number(2.5e9) == "2.5B" && tick_number(4e13) == "40T",
          "large axis captions differ from upstream");
    check(tooltip_number(-1234.5678) == "-1,234.568", "grouping or decimals differ from upstream");
    check(tooltip_number(99999.9996) == "100,000", "rounding below 100,000 differs from upstream");
    check(tooltip_number(100000) == "100K" && tooltip_number(1234567) == "1.2M", "shortened values differ");
    check(tooltip_number(-987654321) == "-987.6M" && tooltip_number(5e15) == "5000T", "large values differ");
    check(tooltip_number(12.3456) == "12.346" && tooltip_number(0.0004) == "0" && tooltip_number(-0.0004) == "0",
          "fractions differ from upstream");
    check(tooltip_percentage(1, 3) == "33.3%" && tooltip_percentage(5, 0) == "0%", "percentages differ");

    // Areas answer inside their shape; points answer the nearest one in reach.
    std::vector<ChartTarget> targets(3);
    targets[0].shape = {{0, 0}, {10, 0}, {10, 10}, {0, 10}};
    targets[1].anchor = {20, 5};
    targets[1].reach = 4;
    targets[2].anchor = {24, 5};
    targets[2].reach = 4;
    check(hit_target(targets, {5, 5}) == 0u && !hit_target(targets, {10.5, 5}), "band hit testing failed");
    check(hit_target(targets, {21, 5}) == 1u && hit_target(targets, {23, 5}) == 2u, "nearest point was not chosen");
    check(!hit_target(targets, {30, 5}) && !hit_target({}, {0, 0}), "a point out of reach answered");
    std::vector<ChartTarget> triangle(1);
    triangle[0].shape = {{0, 0}, {10, 0}, {0, 10}};
    check(hit_target(triangle, {2, 2}) && !hit_target(triangle, {8, 8}), "polygon hit testing failed");

    targets[0].tip = {"Q1", {{"Revenue", "120", {}}, {"Costs", "No data", {}}}};
    check(spoken(targets[0].tip) == "Q1, Revenue: 120, Costs: No data", "spoken tooltip text changed");
    check(spoken({"South", {{"South", "6", {}}}}) == "South: 6", "a slice was named twice when spoken");
    check(spoken({"", {{"Value", "3", {}}}}) == "Value: 3", "an unlabelled tooltip gained a separator");
    std::cout << "Chart curves, tooltip values and hit testing match upstream.\n";
}
