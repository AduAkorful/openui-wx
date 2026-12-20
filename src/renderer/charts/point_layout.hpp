#pragma once

#include "charts/axis_scale.hpp"
#include "controls/data_table.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace openui::wx::detail {

struct ScatterPoint {
    std::size_t dataset;
    double x;
    double y;
    double size;
};

struct ScatterLayout {
    NumericScale x;
    NumericScale y;
    std::vector<ScatterPoint> points;
};

inline ScatterLayout layout_scatter(const NativeRows& rows) {
    ScatterLayout result;
    if (rows.size() < 2) return result;
    double min_x = std::numeric_limits<double>::max(), max_x = -min_x;
    double min_y = std::numeric_limits<double>::max(), max_y = -min_y;
    double max_z = 0;
    for (std::size_t index = 1; index < rows.size(); ++index) {
        const auto& row = rows[index];
        min_x = std::min(min_x, *row[1].number);
        max_x = std::max(max_x, *row[1].number);
        min_y = std::min(min_y, *row[2].number);
        max_y = std::max(max_y, *row[2].number);
        max_z = std::max(max_z, row[3].number.value_or(0));
    }
    // Upstream nices both scatter scales; neither is anchored at zero.
    result.x = numeric_scale(min_x, max_x).niced();
    result.y = numeric_scale(min_y, max_y).niced();
    for (std::size_t index = 1; index < rows.size(); ++index) {
        const auto& row = rows[index];
        const double z = row[3].number.value_or(0);
        result.points.push_back({static_cast<std::size_t>(*row[0].number),
                                 result.x.unit(*row[1].number), result.y.unit(*row[2].number),
                                 z > 0 ? std::sqrt(z / max_z) : 0});
    }
    return result;
}

struct RadarLayout {
    NumericScale scale;
    std::vector<std::vector<std::optional<double>>> radii;
    bool has_sample = false;
};

inline RadarLayout layout_radar(const NativeRows& rows) {
    RadarLayout result;
    if (rows.empty()) return result;
    double minimum = 0, maximum = 0;
    const auto categories = rows.front().size();
    for (std::size_t series = 1; series < rows.size(); ++series) {
        for (std::size_t index = 1; index < rows[series].size() && index <= categories; ++index) {
            if (const auto number = rows[series][index].number) {
                result.has_sample = true;
                minimum = std::min(minimum, *number);
                maximum = std::max(maximum, *number);
            }
        }
    }
    result.scale = numeric_scale(minimum, maximum);
    if (minimum == 0 && maximum == 0) result.scale = NumericScale{};
    for (std::size_t series = 1; series < rows.size(); ++series) {
        auto& radii = result.radii.emplace_back(categories);
        for (std::size_t index = 1; index < rows[series].size() && index <= categories; ++index) {
            if (const auto number = rows[series][index].number) radii[index - 1] = result.scale.unit(*number);
        }
    }
    return result;
}

} // namespace openui::wx::detail
