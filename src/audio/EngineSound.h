#pragma once
// Phase 6: sample-based AMG V8 engine sound.
//
// Four seamless loops cut from a CC0 recording of an AMG V8 (Freesound #505321, see
// tools/audio/build_engine_layers.py and docs/ASSETS.md), each pitch-flattened to a known
// rpm: idle (889), raised idle (1136), cruise / overrun (2031) and on-load (1946).
//
// Every output sample each layer is read at  rate = rpm / ref_rpm  (resampling = pitch
// follows the tachometer exactly, because a V8's firing frequency is rpm / 15). Layers are
// blended with equal-power crossfades: along log(rpm) between neighbouring off-load layers,
// then between the off-load and on-load mixes by the (smoothed) throttle. Above ~1.4x a
// pre-filtered copy of each loop is faded in so that pitching up does not alias.
// On top: overrun pops after a lift-off at high rpm, a low synthesised order layer that
// keeps the pitch defined when the loops are stretched far (5,000+ rpm), and road / wind
// noise that grows with speed. The same class renders the soundtrack of recorded videos
// offline (renderEngineTrack), so the video audio is exactly what the game plays.
#include <random>
#include <string>
#include <vector>

namespace sv::audio {

struct EngineControl { bool on = false; float rpm = 900.0f, throttle = 0.0f, speed = 0.0f; };

class EngineSound {
public:
    bool load(const std::string& dir);   // reads amg_v8_layers.txt + the WAV loops
    bool loaded() const { return !m_layers.empty(); }
    // adds `frames` interleaved stereo samples at 44.1 kHz to out
    void render(float* out, int frames, const EngineControl& c);

private:
    struct Layer {
        std::string name;
        std::vector<float> raw, soft;    // soft: low-passed copy for high playback rates
        float refRpm = 1000.0f, load = 0.0f;
        double pos = 0.0;
    };
    std::vector<Layer> m_layers;
    int m_idle = -1, m_idleHi = -1, m_cruise = -1, m_load = -1;
    float m_rpm = 900.0f, m_thr = 0.0f, m_gain = 0.0f, m_speed = 0.0f;
    float m_peakThr = 0.0f, m_popTime = 0.0f, m_pop = 0.0f, m_popLp = 0.0f, m_popThump = 0.0f, m_thumpPhase = 0.0f;
    float m_phase = 0.0f, m_noiseLp = 0.0f, m_road1 = 0.0f, m_road2 = 0.0f, m_wind = 0.0f;
    std::mt19937 m_rng{1234};
};

// Offline soundtrack for --record: one control frame per video frame
bool renderEngineTrack(const std::vector<EngineControl>& frames, float fps, const std::string& assetDir, const std::string& wavPath);

} // namespace sv::audio
