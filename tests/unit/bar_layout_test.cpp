#include "charts/bar_layout.hpp"

#include <cstdlib>
#include <iostream>
#include <limits>

using openui::wx::detail::horizontal_rows;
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

    // Upstream's horizontal rows: a 24-pixel label band, 16-pixel bars 10 apart, 16 below.
    const auto grouped = horizontal_rows(3, 2, 24, 1);
    check(grouped.group == 24 + 16 + 10 + 16 + 16 && grouped.content == 3 * grouped.group,
          "grouped horizontal rows stack a bar per slot under the label");
    check(grouped.bar_top(0) == 24 && grouped.bar_top(1) == 50, "a slot's bar sits below the one before it");
    const auto stacked = horizontal_rows(2, 1, 24, 2);
    check(stacked.group == 24 + 2 * (16 + 16), "rows scale with the display");
    check(horizontal_rows(1, 1, 24, 1).content == 80, "a lone row keeps 80 pixels");
    check(horizontal_rows(0, 1, 24, 1).content == 0, "no rows take no room");
}
