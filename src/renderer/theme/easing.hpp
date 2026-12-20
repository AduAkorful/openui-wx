#pragma once

namespace openui::wx::detail {

// CSS's ease-out timing function, cubic-bezier(0, 0, 0.58, 1): the eased progress at time
// `t` in [0, 1]. The curve's x is solved by bisection, which is exact enough for a frame.
inline double css_ease_out(double t) {
    if (t <= 0) return 0;
    if (t >= 1) return 1;
    const auto x = [](double s) { return 3 * (1 - s) * s * s * 0.58 + s * s * s; };
    double low = 0;
    double high = 1;
    for (int step = 0; step < 30; ++step) {
        const double middle = (low + high) / 2;
        (x(middle) < t ? low : high) = middle;
    }
    const double s = (low + high) / 2;
    return 3 * (1 - s) * s * s + s * s * s;
}

} // namespace openui::wx::detail
