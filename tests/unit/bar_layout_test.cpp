#include "charts/bar_layout.hpp"

#include <cstdlib>
#include <iostream>
#include <limits>

using openui::wx::detail::layout_bars;
using openui::wx::detail::NativeRows;

namespace {

void check(bool condition, const char* message) {
    if (!condition) {
        std::cerr << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}

} // namespace

int main() {
    const double biggest = std::numeric_limits<double>::max();
    const NativeRows rows{
        {{"First", {}}, {"Second", {}}},
        {{"One", 0}, {"", biggest}, {"", -biggest}},
        {{"Two", 1}, {"", -biggest}, {"", {}}},
        {{"Three", 0}, {"", biggest}, {"", biggest}},
        {{"Four", 0}, {"", -biggest}, {"", -biggest}},
        {{"Five", 0}, {"", 0}, {"", {}}},
    };
    const auto bars = layout_bars(rows, biggest);
    check(bars.slots == 2 && bars.segments.size() == 7, "grouped slots, zero and missing samples");
    check(bars.low == -2 && bars.high == 2, "stack domain uses separate signed sums without overflow");
    const auto& segments = bars.segments;
    check(segments[0].from == 0 && segments[0].to == 1 && segments[0].slot == 0,
          "first positive starts at zero");
    check(segments[1].from == 0 && segments[1].to == -1 && segments[1].category == 1,
          "second category starts at zero");
    check(segments[2].from == 0 && segments[2].to == -1 && segments[2].slot == 1,
          "another group has independent totals");
    check(segments[3].from == 1 && segments[3].to == 2, "positive stack accumulates");
    check(segments[4].from == 0 && segments[4].to == 1 && segments[4].category == 1,
          "positive and negative stacks are independent");
    check(segments[5].from == 0 && segments[5].to == -1, "negative stack starts independently");
    check(segments[6].from == -1 && segments[6].to == -2, "negative stack accumulates");
    check(layout_bars({}, 1).segments.empty(), "empty chart");
}
