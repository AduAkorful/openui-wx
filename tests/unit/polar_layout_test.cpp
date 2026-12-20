#include "charts/polar_layout.hpp"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>

using openui::wx::detail::layout_polar;
using openui::wx::detail::NativeRows;

namespace {

void check(bool condition, const char* message) {
    if (!condition) {
        std::cerr << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}

bool near(double a, double b) { return std::abs(a - b) < 1e-12; }

} // namespace

int main() {
    const double biggest = std::numeric_limits<double>::max();
    const NativeRows values{
        {{"A", {}}, {"Missing", {}}, {"B", {}}, {"Negative", {}}, {"Zero", {}}, {"C", {}}},
        {{"Value", {}}, {"", biggest}, {"", {}}, {"", biggest / 2}, {"", -biggest}, {"", 0}, {"", biggest}},
    };
    const auto pie = layout_polar(values, false);
    check(pie.size() == 3, "pie excludes missing, zero and negative samples");
    check(pie[0].category == 0 && pie[1].category == 2 && pie[2].category == 5, "category indices retained");
    check(pie[0].start == 0 && near(pie[0].end, 0.4), "first pie share normalized without overflowing");
    check(near(pie[1].start, 0.4) && near(pie[1].end, 0.6), "second pie share touches first");
    check(near(pie[2].start, 0.6) && pie[2].end == 1, "final pie share closes the sweep");

    const auto radial = layout_polar(values, true);
    check(radial.size() == 3 && radial[0].start == 0 && radial[0].end == 1 && radial[1].start == 0
              && radial[1].end == 0.5 && radial[2].start == 0 && radial[2].end == 1,
          "radial sweeps use independent maxima");

    const NativeRows empty_values{{{"A", {}}, {"B", {}}}, {{"Value", {}}, {"", 0}, {"", -3}}};
    check(layout_polar(empty_values, false).empty() && layout_polar(empty_values, true).empty(), "nonpositive domain");
    check(layout_polar({}, true).empty(), "empty chart");
    const NativeRows single{{{"A", {}}}, {{"Value", {}}, {"", std::numeric_limits<double>::denorm_min()}}};
    const auto one = layout_polar(single, false);
    check(one.size() == 1 && one[0].start == 0 && one[0].end == 1, "single subnormal sample fills the sweep");
}
