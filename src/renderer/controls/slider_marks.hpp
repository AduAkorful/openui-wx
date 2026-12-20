#pragma once

#include <algorithm>

namespace openui::wx::detail {

// How many steps apart a slider's marks sit so that marks at least `gap` pixels apart fit in
// `width`: 1, 2 or 5 times a power of ten, so the marks stay on round steps. Zero when there
// is nothing to mark.
inline int mark_stride(int steps, double width, double gap) {
    if (steps <= 0 || width <= 0) return 0;
    for (long long power = 1;; power *= 10) {
        for (const int factor : {1, 2, 5}) {
            const auto stride = power * factor;
            if (stride >= steps || width * static_cast<double>(stride) / steps >= gap) {
                return static_cast<int>(std::min<long long>(stride, steps));
            }
        }
    }
}

} // namespace openui::wx::detail
