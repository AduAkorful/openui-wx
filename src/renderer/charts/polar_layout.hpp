#pragma once

#include "controls/data_table.hpp"

#include <algorithm>
#include <cstddef>
#include <vector>

namespace openui::wx::detail {

struct PolarSegment {
    std::size_t category;
    double start;
    double end;
};

// Angles are fractions of one sweep. Pie fractions sum to one, whereas each
// radial ring is scaled independently against the largest positive value.
// Scaling before summing avoids overflowing even at the finite double limit.
inline std::vector<PolarSegment> layout_polar(const NativeRows& rows, bool radial) {
    std::vector<PolarSegment> segments;
    if (rows.size() < 2 || rows[1].empty()) return segments;
    const auto count = std::min(rows[0].size(), rows[1].size() - 1);
    double maximum = 0;
    for (std::size_t index = 0; index < count; ++index) {
        maximum = std::max(maximum, rows[1][index + 1].number.value_or(0));
    }
    if (maximum <= 0) return segments;

    double total = 0;
    for (std::size_t index = 0; index < count; ++index) {
        const auto value = rows[1][index + 1].number.value_or(0);
        if (value <= 0) continue;
        const double fraction = value / maximum;
        if (fraction == 0) continue;
        segments.push_back({index, 0, fraction});
        total += fraction;
    }
    if (!radial && !segments.empty()) {
        double cumulative = 0;
        for (auto& segment : segments) {
            const double weight = segment.end;
            segment.start = std::clamp(cumulative / total, 0.0, 1.0);
            cumulative += weight;
            segment.end = std::clamp(cumulative / total, segment.start, 1.0);
        }
        segments.back().end = 1;
    }
    return segments;
}

} // namespace openui::wx::detail
