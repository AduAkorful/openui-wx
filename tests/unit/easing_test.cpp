#include "theme/easing.hpp"

#include <cmath>
#include <cstdio>

using openui::wx::detail::css_ease_out;

namespace {

bool near(double actual, double expected) {
    return std::abs(actual - expected) < 1e-4;
}

} // namespace

int main() {
    // Reference values of cubic-bezier(0, 0, 0.58, 1).
    const bool ends = css_ease_out(0) == 0 && near(css_ease_out(1), 1) && css_ease_out(-1) == 0
                      && near(css_ease_out(2), 1);
    const bool curve = near(css_ease_out(0.25), 0.378138) && near(css_ease_out(0.5), 0.684643)
                       && near(css_ease_out(0.75), 0.906535);
    bool rising = true;
    for (int step = 1; step <= 100; ++step) rising = rising && css_ease_out(step / 100.0) > css_ease_out((step - 1) / 100.0);
    if (!ends || !curve || !rising) {
        std::fprintf(stderr, "ease-out curve: ends %d, curve %d, rising %d\n", ends, curve, rising);
        return 1;
    }
    return 0;
}
