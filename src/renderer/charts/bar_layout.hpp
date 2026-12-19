#pragma once

#include "controls/data_table.hpp"

#include <algorithm>
#include <cmath>

namespace openui::wx::detail {

struct BarSegment {
    std::size_t series;
    std::size_t category;
    std::size_t slot;
    double from;
    double to;
};

struct BarLayout {
    std::size_t slots = 0;
    double low = 0;
    double high = 0;
    std::vector<BarSegment> segments;
};

// Each series header carries its slot index. Accumulate in normalized units
// so summing individually finite input values cannot overflow a double.
inline BarLayout layout_bars(const NativeRows& rows, double magnitude) {
    BarLayout result;
    if (rows.empty()) return result;
    const auto categories = rows.front().size();
    for (std::size_t series = 1; series < rows.size(); ++series) {
        const auto slot = static_cast<std::size_t>(*rows[series].front().number);
        result.slots = std::max(result.slots, slot + 1);
    }
    struct Totals { double positive = 0; double negative = 0; };
    std::vector<Totals> totals(result.slots * categories);
    for (std::size_t series = 1; series < rows.size(); ++series) {
        const auto slot = static_cast<std::size_t>(*rows[series].front().number);
        for (std::size_t point = 1; point < rows[series].size() && point <= categories; ++point) {
            const auto number = rows[series][point].number;
            if (!number || *number == 0) continue;
            auto& total = totals[slot * categories + point - 1];
            auto& end = *number > 0 ? total.positive : total.negative;
            const double start = end;
            end += *number / magnitude;
            result.segments.push_back({series - 1, point - 1, slot, start, end});
            result.low = std::min(result.low, end);
            result.high = std::max(result.high, end);
        }
    }
    return result;
}

} // namespace openui::wx::detail
