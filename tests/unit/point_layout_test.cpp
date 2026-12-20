#include "charts/point_layout.hpp"

#include <cstdlib>
#include <iostream>
#include <limits>

using openui::wx::detail::layout_radar;
using openui::wx::detail::layout_scatter;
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
    const NativeRows scatter{
        {{"Dataset", {}}, {"X", {}}, {"Y", {}}, {"Z", {}}}, {{"A", 0}, {"", -biggest}, {"", 3}, {"", biggest}},
        {{"A", 0}, {"", 0}, {"", 3}, {"", biggest / 4}},    {{"B", 1}, {"", biggest}, {"", 3}, {"", -4}},
        {{"B", 1}, {"", biggest}, {"", 3}, {"", {}}},
    };
    const auto points = layout_scatter(scatter);
    check(points.points.size() == 4, "all complete points retained");
    check(points.points[0].x == 0 && points.points[1].x == 0.5 && points.points[2].x == 1,
          "signed extreme scatter domain normalized without overflow");
    check(points.points[0].y == 0.5 && points.points[3].y == 0.5, "constant coordinate centered");
    check(points.points[0].size == 1 && points.points[1].size == 0.5 && points.points[2].size == 0
              && points.points[3].size == 0 && points.points[2].dataset == 1,
          "optional positive bubble sizes and dataset identity");

    const NativeRows radar{
        {{"A", {}}, {"B", {}}, {"C", {}}, {"D", {}}},
        {{"First", {}}, {"", -biggest}, {"", {}}, {"", biggest}, {"", 0}},
        {{"Second", {}}, {"", biggest / 2}, {"", 0}},
    };
    const auto spokes = layout_radar(radar);
    check(spokes.has_sample && spokes.radii.size() == 2 && spokes.radii[0].size() == 4, "radar shape");
    check(spokes.radii[0][0] == 0 && !spokes.radii[0][1] && spokes.radii[0][2] == 1 && spokes.radii[0][3] == 0.5,
          "signed radar scale and gaps");
    check(near(*spokes.radii[1][0], 0.75) && !spokes.radii[1][2], "radar short series preserves gaps");
    const NativeRows zero{{{"A", {}}, {"B", {}}, {"C", {}}}, {{"One", {}}, {"", 0}, {"", 0}, {"", 0}}};
    check(layout_radar(zero).radii[0][0] == 0, "zero radar sample at center");
    check(layout_scatter({}).points.empty() && !layout_radar({}).has_sample, "empty charts");
}
