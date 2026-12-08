#pragma once
// Phase 5: start-up progress. The scene build runs on the main thread (it creates GL
// objects), so instead of a worker thread the builders report progress at each stage and
// on every model load; the application's handler redraws a loading screen at most every
// 50 ms and pumps window messages, so Windows never marks the window "Not Responding".
#include <functional>
#include <string>

namespace sv::loading {

using Handler = std::function<void(float fraction, const std::string& stage)>;

inline Handler& handler() { static Handler h; return h; }
inline float& lastFraction() { static float f = 0.0f; return f; }
inline std::string& lastStage() { static std::string s = "Starting"; return s; }

// a new stage at 'fraction' (0..1) of the whole start-up
inline void report(float fraction, const std::string& stage) {
    lastFraction() = fraction;
    lastStage() = stage;
    if (handler()) handler()(fraction, stage);
}
// keep the window alive inside a long stage (the handler throttles)
inline void pump() {
    if (handler()) handler()(lastFraction(), lastStage());
}

} // namespace sv::loading
