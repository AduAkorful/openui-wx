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
    struct Totals {
        double positive = 0;
        double negative = 0;
    };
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

// Upstream's horizontal bar rows, in pixels at the given scale: each category is a label band
// above its bars, 16 pixels thick and 10 apart (one per slot), then 16 pixels before the next.
struct HorizontalRows {
    double label = 0;
    double bar = 0;
    double gap = 0;
    double group = 0;
    // All the rows together. A lone row keeps 80 pixels so it does not collapse to a sliver.
    double content = 0;

    // Where a slot's bar starts below the top of its row.
    double bar_top(std::size_t slot) const { return label + static_cast<double>(slot) * (bar + gap); }
};

inline HorizontalRows horizontal_rows(std::size_t categories, std::size_t slots, double label, double scale) {
    HorizontalRows rows;
    rows.label = label;
    rows.bar = 16 * scale;
    rows.gap = 10 * scale;
    const auto bars = static_cast<double>(std::max<std::size_t>(1, slots));
    rows.group = bars * rows.bar + (bars - 1) * rows.gap + label + 16 * scale;
    rows.content = static_cast<double>(categories) * rows.group;
    if (categories == 1) rows.content = std::max(rows.content, 80 * scale);
    return rows;
}

} // namespace openui::wx::detail
