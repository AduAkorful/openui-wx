#pragma once

// Wall-clock playback of a recorded trace at an adjustable speed.

#include <array>
#include <chrono>
#include <cstdint>
#include <optional>
#include <string_view>

namespace openui::workbench {

struct TraceSpeed {
    std::string_view label;
    long double factor;
};

inline constexpr std::array trace_speeds{
    TraceSpeed{"0.25×", 0.25L}, TraceSpeed{"0.5×", 0.5L}, TraceSpeed{"1×", 1.0L},
    TraceSpeed{"2×", 2.0L}, TraceSpeed{"4×", 4.0L},
};
inline constexpr int normal_trace_speed = 2;

class TracePlaybackClock {
public:
    using Clock = std::chrono::steady_clock;

    bool running() const { return started_.has_value(); }

    void reset(std::uint64_t origin_ms) {
        origin_ms_ = origin_ms;
        elapsed_ms_ = 0;
        started_.reset();
    }

    void play(Clock::time_point now) {
        if (!running()) started_ = now;
    }

    void pause(Clock::time_point now) {
        elapsed_ms_ = elapsed(now);
        started_.reset();
    }

    void set_speed(long double speed, Clock::time_point now) {
        if (running()) {
            elapsed_ms_ = elapsed(now);
            started_ = now;
        }
        speed_ = speed;
    }

    long double remaining(std::uint64_t event_ms, Clock::time_point now) const {
        return (static_cast<long double>(event_ms - origin_ms_) - elapsed(now)) / speed_;
    }

private:
    long double elapsed(Clock::time_point now) const {
        return elapsed_ms_ + (started_
            ? std::chrono::duration<long double, std::milli>(now - *started_).count() * speed_
            : 0);
    }

    std::optional<Clock::time_point> started_;
    std::uint64_t origin_ms_ = 0;
    long double elapsed_ms_ = 0;
    long double speed_ = trace_speeds[normal_trace_speed].factor;
};

} // namespace openui::workbench
