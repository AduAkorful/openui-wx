#include "controls/slider_marks.hpp"

#include <cstdlib>
#include <iostream>
#include <string>

using openui::wx::detail::mark_stride;

namespace {

void check(bool condition, const std::string& message) {
    if (!condition) {
        std::cerr << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}

} // namespace

int main() {
    // Every step is marked while the marks sit far enough apart.
    check(mark_stride(6, 600, 6) == 1, "six steps across 600 pixels are not all marked");
    check(mark_stride(100, 600, 6) == 1, "a hundred steps 6 pixels apart are not all marked");
    // Closer steps thin to round strides: 2, 5, 10, 20, 50, ...
    check(mark_stride(100, 580, 6) == 2, "a hundred steps in 580 pixels do not mark every second step");
    check(mark_stride(4000, 580, 6) == 50, "four thousand steps in 580 pixels do not mark every fiftieth");
    check(mark_stride(4096, 100, 6) == 500, "4,096 steps in 100 pixels do not mark every five hundredth");
    // A stride never passes the last step, so both ends stay marked.
    check(mark_stride(3, 4, 6) == 3, "a stride passes the last step");
    // Nothing to mark: no steps, or no room yet.
    check(mark_stride(0, 600, 6) == 0, "a slider with no steps is marked");
    check(mark_stride(10, 0, 6) == 0, "a slider with no width is marked");
    return EXIT_SUCCESS;
}
