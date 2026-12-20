#include "charts/axis_scale.hpp"

#include <cstdlib>
#include <iostream>
#include <limits>
#include <string>
#include <utility>
#include <vector>

using openui::wx::detail::AxisTickFormat;
using openui::wx::detail::fit_axis_ticks;
using openui::wx::detail::js_fixed;
using openui::wx::detail::js_round;
using openui::wx::detail::nice;
using openui::wx::detail::numeric_scale;
using openui::wx::detail::NumericScale;
using openui::wx::detail::shortest_number;
using openui::wx::detail::tick_increment;
using openui::wx::detail::tick_number;
using openui::wx::detail::TickFit;
using openui::wx::detail::ticks;
using openui::wx::detail::vertical_tick_count;

namespace {

void check(bool condition, const std::string& message) {
    if (!condition) {
        std::cerr << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}

std::string join(const std::vector<double>& values) {
    std::string text;
    for (const double value : values) text += (text.empty() ? "" : ",") + shortest_number(value).ToStdString();
    return text;
}

std::string captions(const std::vector<double>& values) {
    const AxisTickFormat format(values);
    std::string text;
    for (const double value : values) text += (text.empty() ? "" : ",") + format(value).ToStdString();
    return text;
}

// Expected values come from d3-array 3.2.5 and d3-scale 4.0.3 under node, and from upstream's
// own layoutNumericXTicks and createAxisTickFormatter with every character 7px wide.
void d3_ticks() {
    const auto expect = [](double start, double stop, double count, const std::string& expected) {
        const auto actual = join(ticks(start, stop, count));
        check(actual == expected, "ticks(" + std::to_string(start) + ", " + std::to_string(stop) + ", "
                                      + std::to_string(count) + ") gave " + actual + ", d3 gives " + expected);
    };
    expect(0, 22, 10, "0,2,4,6,8,10,12,14,16,18,20,22");
    expect(0, 22, 5, "0,5,10,15,20");
    expect(0, 3.1e6, 5, "0,500000,1000000,1500000,2000000,2500000,3000000");
    expect(-3, 12500, 4, "0,2000,4000,6000,8000,10000,12000");
    expect(0.1, 0.9, 5, "0.2,0.4,0.6,0.8");
    expect(0, 1, 10, "0,0.1,0.2,0.3,0.4,0.5,0.6,0.7,0.8,0.9,1");
    expect(-0.37, 0.82, 6, "-0.2,0,0.2,0.4,0.6,0.8");
    expect(0, 7, 2, "0,5");
    expect(2, 3, 1, "2,3");
    expect(-1e9, 2.5e9, 3, "-1000000000,0,1000000000,2000000000");
    expect(0.001, 0.0025, 4, "0.001,0.0015,0.002,0.0025");
    expect(9.5, 10.25, 2, "9.5,10");
    expect(5, 5, 10, "5");
    expect(22, 0, 5, "20,15,10,5,0");
    check(ticks(0, 1, 0).empty() && ticks(0, 1, -1).empty(), "no ticks for a count of zero or less");
    check(tick_increment(0, 22, 10) == 2 && tick_increment(0.1, 0.9, 5) == -5
              && tick_increment(0.001, 0.0025, 4) == -2000,
          "tick increments, negative for fractional steps");
    check(js_round(2.5) == 3 && js_round(-2.5) == -2 && js_round(-2.6) == -3, "JavaScript rounding of halves");
}

void d3_nice() {
    const auto expect = [](double start, double stop, double from, double to) {
        const auto [low, high] = nice(start, stop);
        check(low == from && high == to, "nice(" + std::to_string(start) + ", " + std::to_string(stop) + ") gave "
                                             + join({low, high}) + ", d3 gives " + join({from, to}));
    };
    expect(0, 22, 0, 22);
    expect(0, 3.1e6, 0, 3.5e6);
    expect(-3, 12500, -1000, 13000);
    expect(0.13, 0.87, 0.1, 0.9);
    expect(-0.37, 0.82, -0.4, 0.9);
    expect(-2.2, -0.4, -2.2, -0.4);
    expect(1.5, 4.5, 1, 5);
    expect(0, 1e-7, 0, 1e-7);
    expect(123456, 987654, 100000, 1000000);
    expect(3, 3, 3, 3);
    expect(22.5, 0.5, 24, 0);
    const double biggest = std::numeric_limits<double>::max();
    expect(-biggest, biggest, -biggest, biggest);
}

void upstream_captions() {
    const auto expect = [](const std::vector<double>& values, const std::string& expected) {
        const auto actual = captions(values);
        check(actual == expected, "captions " + actual + ", upstream gives " + expected);
    };
    expect({0, 0.2, 0.4}, "0,0.2,0.4");
    expect({0.001, 0.0015}, "0.0010,0.0015");
    expect({-1e9, 0, 1e9}, "-1.0B,0,1.0B");
    expect({0, 500000, 1e6}, "0,500K,1.0M");
    expect({0.30000000000000004, 0.4}, "0.3,0.4");
    expect({-2, -1.5}, "-2.0,-1.5");
    expect({5}, "5");
    expect({0.125}, "0.13");
    expect({0, 2500, 5000, 7500, 10000, 12500}, "0,2.5K,5.0K,7.5K,10K,13K");
    check(js_fixed(2.5, 0) == "3" && js_fixed(-2.5, 0) == "-3" && js_fixed(0.35, 1) == "0.3"
              && js_fixed(-0.0, 1) == "0.0" && js_fixed(-0.001, 1) == "-0.0" && js_fixed(1e21, 2) == "1e+21"
              && js_fixed(-2e22, 1) == "-2e+22",
          "toFixed rounding");
    check(tick_number(5.5) == "5.50" && tick_number(-0.0) == "0" && tick_number(999) == "999"
              && tick_number(-12) == "-12",
          "numberTickFormatter below 1,000");
    check(tick_number(1000) == "1.0K" && tick_number(1200) == "1.2K" && tick_number(22000) == "22K"
              && tick_number(-3.4e6) == "-3.4M" && tick_number(2.5e9) == "2.5B" && tick_number(4e13) == "40T",
          "numberTickFormatter units");
    check(shortest_number(0.5) == "0.5" && shortest_number(-0.0) == "0" && shortest_number(0.1 + 0.2) == "0.30000000000000004"
              && shortest_number(500000) == "500000" && shortest_number(-1.5e21) == "-1.5e+21"
              && shortest_number(1e21) == "1e+21" && shortest_number(1.25e-7) == "1.25e-7"
              && shortest_number(0.000001) == "0.000001" && shortest_number(123.456) == "123.456",
          "String(value)");
}

std::string fitted(double start, double stop, double width, bool edge_align) {
    const auto scale = numeric_scale(start, stop).niced();
    const auto placed = fit_axis_ticks(
        scale, TickFit{width, 60, 4, edge_align}, [&](double fraction) { return fraction * width; },
        [](const wxString& caption) { return 7.0 * static_cast<double>(caption.length()); });
    std::string text;
    for (const auto& tick : placed) {
        const auto anchor = tick.left == tick.x ? "start" : tick.left + 7.0 * tick.caption.length() == tick.x ? "end"
                                                                                                                 : "middle";
        text += (text.empty() ? "" : ",") + tick.caption.ToStdString() + ":" + anchor;
    }
    return text;
}

void upstream_fit() {
    const auto expect = [](double start, double stop, double width, bool edge_align, const std::string& expected) {
        const auto actual = fitted(start, stop, width, edge_align);
        check(actual == expected, "fitted " + actual + ", upstream gives " + expected);
    };
    expect(0, 22, 400, true, "0:start,5:middle,10:middle,15:middle,20:end");
    expect(-3, 12500, 300, true, "0:start,2.0K:middle,4.0K:middle,6.0K:middle,8.0K:middle,10K:middle,12K:end");
    expect(0, 3.1e6, 130, true, "0:start,2.0M:end");
    expect(1.5, 4.5, 500, false,
           "1.0:start,1.5:middle,2.0:middle,2.5:middle,3.0:middle,3.5:middle,4.0:middle,4.5:middle,5.0:end");
    expect(0.13, 0.87, 90, false, "0.5:middle");
    expect(0, 1e-7, 200, false, "0:start,0.00000005:middle");
    check(fitted(0, 22, 0, true).empty(), "no room, no ticks");
}

void scales() {
    const auto scale = NumericScale{12500, -3.0 / 12500, 1, std::nullopt}.niced();
    check(scale.real && scale.real->first == -1000 && scale.real->second == 13000, "niced real ends");
    const auto marks = scale.ticks(4);
    check(marks.size() == 3 && marks[0].caption == "0" && marks[1].caption == "5.0K" && marks[2].caption == "10K",
          "niced ticks");
    check(std::abs(marks.front().fraction - 1000.0 / 14000) < 1e-12 && std::abs(scale.unit(13000) - 1) < 1e-12,
          "tick fractions along the niced domain");

    // d3 leaves a domain of ±DBL_MAX as it is, and its ticks overflow, so it is divided evenly.
    const double biggest = std::numeric_limits<double>::max();
    const auto huge = numeric_scale(-biggest, biggest).niced();
    check(huge.low == -1 && huge.high == 1, "an overflowing domain is kept");
    const auto even = huge.ticks(4);
    check(even.size() == 5 && even[2].fraction == 0.5 && even[2].caption == "0"
              && even[4].caption == "1.797693134862316e+296T",
          "an overflowing domain is divided evenly");
    check(vertical_tick_count(296, 40) == 7 && vertical_tick_count(50, 40) == 2, "a tick per 40px, at least two");
}

} // namespace

int main() {
    d3_ticks();
    d3_nice();
    upstream_captions();
    upstream_fit();
    scales();
    return EXIT_SUCCESS;
}
