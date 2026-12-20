#pragma once

#include "charts/chart_hover.hpp"

#include <wx/string.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

namespace openui::wx::detail {

// d3-array 3's ticks and tickIncrement and d3-scale 4's linear nice(), ported step for step
// so an axis lands on the round values upstream's does: 0, 5, 10, 15, 20 rather than its
// domain divided evenly.

// JavaScript's Math.round, which takes halves toward positive infinity.
inline double js_round(double value) {
    const double rounded = std::round(value);
    return rounded - value == -0.5 ? rounded + 1 : rounded;
}

// The ticks first..last of one step. A negative increment -k stands for a step of 1/k, which
// keeps fractional ticks exact: tick i is i / k rather than i * 0.1.
struct TickSpec {
    double first = 0;
    double last = -1;
    double increment = 0;
};

inline TickSpec tick_spec(double start, double stop, double count) {
    static const double e10 = std::sqrt(50.0), e5 = std::sqrt(10.0), e2 = std::sqrt(2.0);
    const double step = (stop - start) / std::max(0.0, count);
    const double power = std::floor(std::log10(step));
    const double error = step / std::pow(10.0, power);
    const double factor = error >= e10 ? 10 : error >= e5 ? 5 : error >= e2 ? 2 : 1;
    TickSpec spec;
    if (power < 0) {
        const double increment = std::pow(10.0, -power) / factor;
        spec.first = js_round(start * increment);
        spec.last = js_round(stop * increment);
        if (spec.first / increment < start) ++spec.first;
        if (spec.last / increment > stop) --spec.last;
        spec.increment = -increment;
    } else {
        const double increment = std::pow(10.0, power) * factor;
        spec.first = js_round(start / increment);
        spec.last = js_round(stop / increment);
        if (spec.first * increment < start) ++spec.first;
        if (spec.last * increment > stop) --spec.last;
        spec.increment = increment;
    }
    if (spec.last < spec.first && 0.5 <= count && count < 2) return tick_spec(start, stop, count * 2);
    return spec;
}

inline double tick_increment(double start, double stop, double count) {
    return tick_spec(start, stop, count).increment;
}

// About count round values from start to stop, as d3's ticks(start, stop, count).
inline std::vector<double> ticks(double start, double stop, double count) {
    if (!(count > 0)) return {};
    if (start == stop) return {start};
    const bool reverse = stop < start;
    const auto spec = reverse ? tick_spec(stop, start, count) : tick_spec(start, stop, count);
    if (!(spec.last >= spec.first)) return {};
    const double length = spec.last - spec.first + 1;
    // d3 would try to allocate whatever a non-finite domain gives; an axis has no use for it.
    if (!(length <= 10000)) return {};
    std::vector<double> result(static_cast<std::size_t>(length));
    for (std::size_t index = 0; index < result.size(); ++index) {
        const double step = static_cast<double>(index);
        const double position = reverse ? spec.last - step : spec.first + step;
        result[index] = spec.increment < 0 ? position / -spec.increment : position * spec.increment;
    }
    return result;
}

// The domain widened to whole steps at both ends, as d3-scale's linear().nice(count). Until
// the step settles it rounds again, at most ten times, and a domain whose step never settles
// is returned unchanged, as d3 leaves it.
inline std::pair<double, double> nice(double start, double stop, double count = 10) {
    const bool reverse = stop < start;
    if (reverse) std::swap(start, stop);
    const auto given = reverse ? std::pair{stop, start} : std::pair{start, stop};
    double previous = std::numeric_limits<double>::quiet_NaN();
    for (int round = 0; round < 10; ++round) {
        const double step = tick_increment(start, stop, count);
        if (step == previous) return reverse ? std::pair{stop, start} : std::pair{start, stop};
        if (step > 0) {
            start = std::floor(start / step) * step;
            stop = std::ceil(stop / step) * step;
        } else if (step < 0) {
            start = std::ceil(start * step) / step;
            stop = std::floor(stop * step) / step;
        } else {
            break;
        }
        previous = step;
    }
    return given;
}

// Upstream's createAxisTickFormatter: as many decimals as the step between the first two
// ticks needs, with zero and values from 1,000 up written as its numberTickFormatter does.
class AxisTickFormat {
public:
    explicit AxisTickFormat(const std::vector<double>& ticks) {
        if (ticks.size() < 2) return;
        const double gap = std::abs(ticks[1] - ticks[0]);
        if (!std::isfinite(gap) || gap == 0) return;
        // Allow for rounding in the subtraction: 0.3 - 0.2 falls just short of 0.1.
        const double rounding = std::max(std::abs(ticks[0]), std::abs(ticks[1])) * std::numeric_limits<double>::epsilon();
        precision_ = static_cast<int>(std::max(0.0, -std::floor(std::log10(gap + rounding))));
    }

    wxString operator()(double value) const {
        if (!precision_ || value == 0 || std::abs(value) >= 1000) return tick_number(value);
        return *precision_ <= 100 ? js_fixed(value, *precision_) : shortest_number(value);
    }

private:
    std::optional<int> precision_;
};

// One tick of an axis: its value, where it falls along the axis from 0 to 1, and its caption.
struct AxisTick {
    double value;
    double fraction;
    wxString caption;
};

// A numeric axis domain. It is kept in units of its magnitude so that even a domain spanning
// ±DBL_MAX has a finite width; a constant domain is centred in a padded range.
struct NumericScale {
    double magnitude = 1;
    double low = 0;
    double high = 1;
    // The real ends once the domain has been niced, for ticks that fall on them exactly.
    std::optional<std::pair<double, double>> real;

    // Where a value falls along the domain, from 0 to 1.
    [[nodiscard]] double unit(double value) const {
        return std::clamp((value / magnitude - low) / (high - low), 0.0, 1.0);
    }

    // The domain widened to round values, as upstream's scales are. A domain whose real ends
    // would overflow is kept as it is.
    [[nodiscard]] NumericScale niced() const {
        const double start = low * magnitude;
        const double stop = high * magnitude;
        if (!std::isfinite(start) || !std::isfinite(stop)) return *this;
        const auto [from, to] = nice(start, stop);
        if (!std::isfinite(from) || !std::isfinite(to) || !(from < to)) return *this;
        return {magnitude, from / magnitude, to / magnitude, std::pair{from, to}};
    }

    // About count round values across a niced domain, as d3's scale.ticks(count), captioned
    // as upstream's axes caption them. A domain that cannot be niced is divided evenly.
    [[nodiscard]] std::vector<AxisTick> ticks(int count) const {
        std::vector<AxisTick> result;
        if (real) {
            const auto values = detail::ticks(real->first, real->second, count);
            const AxisTickFormat format(values);
            for (const double value : values) {
                if (!std::isfinite(value)) return evenly(count);
                result.push_back({value, std::clamp((value / magnitude - low) / (high - low), 0.0, 1.0), format(value)});
            }
            if (!result.empty()) return result;
        }
        return evenly(count);
    }

private:
    [[nodiscard]] std::vector<AxisTick> evenly(int count) const {
        const int parts = std::clamp(count, 1, 4);
        std::vector<AxisTick> result;
        for (int part = 0; part <= parts; ++part) {
            const double fraction = static_cast<double>(part) / parts;
            const double scaled = part == parts ? high : low + (high - low) * fraction;
            const double value = scaled * magnitude;
            result.push_back({value, fraction,
                              std::isfinite(value) ? tick_number(value)
                                                   : wxString::Format("%.2g x %.2g", scaled, magnitude)});
        }
        return result;
    }
};

inline NumericScale numeric_scale(double minimum, double maximum) {
    NumericScale scale;
    scale.magnitude = std::max(std::abs(minimum), std::abs(maximum));
    if (scale.magnitude == 0) scale.magnitude = 1;
    scale.low = minimum / scale.magnitude;
    scale.high = maximum / scale.magnitude;
    if (scale.low == scale.high) {
        scale.low -= 0.5;
        scale.high += 0.5;
    }
    return scale;
}

// A tick placed under a horizontal axis: where its gridline falls and where its caption starts,
// both measured from the left of the space the captions may use.
struct PlacedTick {
    double x;
    double left;
    wxString caption;
};

// How the captions of a horizontal axis may be laid out.
struct TickFit {
    double width;         // the space the captions may use
    double spacing;       // the room to aim for per tick; upstream's is 60px
    double gap;           // the least space between captions; upstream's is 4px
    bool edge_align = false; // whether the first and last captions line up with the ends
};

// Upstream's layoutNumericXTicks. d3 treats the tick count as a hint, so this tries coarser
// steps until every caption fits beside its tick, or else keeps the fullest partial set.
// `position` maps a fraction of the domain to x and `measure` gives a caption's width.
template <class Position, class Measure>
std::vector<PlacedTick> fit_axis_ticks(const NumericScale& scale, const TickFit& fit, Position position,
                                       Measure measure) {
    if (!std::isfinite(fit.width) || fit.width <= 0) return {};
    const int target = std::max(2, static_cast<int>(std::floor(fit.width / fit.spacing)));
    std::vector<PlacedTick> fallback;
    for (int count = target; count >= 2; --count) {
        const auto ticks = scale.ticks(count);
        std::vector<PlacedTick> placed;
        double right = -std::numeric_limits<double>::infinity();
        for (std::size_t index = 0; index < ticks.size(); ++index) {
            const auto& tick = ticks[index];
            const double x = position(tick.fraction);
            // d3 can give a single tick for a count of two; with no step to read the precision
            // from, the value is kept as it is rather than rounded.
            const auto caption = ticks.size() == 1 && std::abs(tick.value) < 1000 ? shortest_number(tick.value)
                                                                                   : tick.caption;
            const double width = std::ceil(measure(caption));
            double left = x - width / 2;
            if (index == 0 && (fit.edge_align || x < width / 2)) {
                left = x;
            } else if (index + 1 == ticks.size() && (fit.edge_align || x + width / 2 > fit.width)) {
                left = x - width;
            }
            if (left < 0 || left + width > fit.width || left < right + fit.gap) continue;
            placed.push_back({x, left, caption});
            right = left + width;
        }
        if (placed.size() == ticks.size() && placed.size() >= 2) return placed;
        // A narrow axis may fit only some; their captions keep the precision of their step.
        if (placed.size() > fallback.size()) fallback = std::move(placed);
    }
    return fallback;
}

// Upstream's resolveTickCount: a tick for about every 40px of a vertical axis, and at least two.
inline int vertical_tick_count(double height, double spacing) {
    return std::max(2, static_cast<int>(std::floor(height / spacing)));
}

} // namespace openui::wx::detail
