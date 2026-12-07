#pragma once
// High-resolution wall clock used for frame timing (delta time) and profiling.
#include <chrono>

namespace sv {

class Timer {
public:
    using Clock = std::chrono::steady_clock;

    Timer() : m_start(Clock::now()), m_last(m_start) {}

    // Seconds since the previous tick() call. Movement and animation are multiplied
    // by this value, which makes them independent of the frame rate.
    double tick() {
        auto now = Clock::now();
        double dt = std::chrono::duration<double>(now - m_last).count();
        m_last = now;
        return dt;
    }

    double elapsed() const { return std::chrono::duration<double>(Clock::now() - m_start).count(); }

    static double nowSeconds() {
        return std::chrono::duration<double>(Clock::now().time_since_epoch()).count();
    }

private:
    Clock::time_point m_start;
    Clock::time_point m_last;
};

} // namespace sv
