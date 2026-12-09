#pragma once
// Phase 6 hotfix: granular V8 engine sound driven by the Jolt vehicle telemetry.
//
// The engine is resynthesised from ~780 single engine cycles (720 degrees of crankshaft,
// all eight cylinders firing once) cut from several real CC0 / CC-BY V8 recordings by
// tools/audio/build_engine_grains.py (see docs/ASSETS.md), sorted into banks:
//     on   exterior, throttle open (full-load gear pulls, sustained throttle)
//     off  exterior, throttle closed (idle, overrun / falling revs)
//     int  inside the cabin, on load
// Pitch-synchronous granular playback (GrainVoice): every cycle of the target rpm one grain
// (two recorded cycles under a Hann window, 50 % overlap) is chosen whose recorded rpm is
// next to the target, so it is resampled by only a few percent - no long-range pitch shift.
// While the rpm follows the recording, the next recorded cycle is taken (the recording plays
// on, with its natural cycle-to-cycle variation); otherwise one of the nearest cycles is
// picked at random (no audible loop) and aligned to the previous grain by waveform
// similarity (WSOLA), so neighbouring grains are in phase.
// The mixer crossfades on / off load with the throttle (equal power), interior / exterior
// with the camera, cuts the ignition for an upshift, adds overrun and shift cracks, and the
// tyre / road layers: rolling roar by speed and surface (paving vs lawn), squeal from the
// longitudinal and lateral slip, wind. The same class renders the --engine-sweep and
// --record soundtracks offline (renderEngineTrack).
#include <array>
#include <cstdint>
#include <random>
#include <string>
#include <vector>

namespace sv::audio {

struct EngineControl {
    bool on = false;
    float rpm = 900.0f, throttle = 0.0f, speed = 0.0f;   // speed m/s
    int gear = 0;
    bool cockpit = false;      // driver's seat camera: the interior mix
    float slip = 0.0f;         // largest combined tyre slip of the wheels on the ground
    float paved = 1.0f;        // share of the grounded wheels on paving (else lawn)
    float grounded = 1.0f;     // share of wheels with ground contact
};

class EngineSound {
public:
    bool load(const std::string& dir);   // assets/audio: v8_grains.wav + v8_grains.txt
    bool loaded() const { return !m_pack.empty(); }
    bool hasStart() const { return !m_start.empty(); }   // the recorded engine start replaces the synthesised one
    // adds `frames` interleaved stereo samples at 44.1 kHz to out
    void render(float* out, int frames, const EngineControl& c);

    struct Mark { double centre; float rpm, period, rms; int next; };
    struct Bank { std::vector<Mark> marks; std::vector<int> byRpm; float lo = 0, hi = 0; };

private:
    struct GrainVoice {
        const Bank* bank = nullptr;
        std::vector<float> acc, wsum;
        int64_t t = 0, nextStart = 0;
        int prev = -1;
        double prevOffset = 0.0;
        std::array<int, 6> recent{-1, -1, -1, -1, -1, -1};
        int recentAt = 0;
        bool active = false;
        std::mt19937 rng;
    };
    float voiceSample(GrainVoice& v, float rpm, bool wanted);
    void spawn(GrainVoice& v, float rpm);
    double align(int j, const GrainVoice& v) const;

    std::vector<float> m_pack, m_pack4;   // the grain recordings; low-passed copy at 1/4 rate
    // recorded engine start (refinement pass): clip, scale to grain rms, catch / hand-over /
    // fade times (s); m_startT < 0 = not starting
    std::vector<float> m_start;
    float m_startScale = 1.0f, m_startCatch = 0.67f, m_startHand = 1.0f, m_startFade = 0.45f, m_startT = -1.0f;
    bool m_wasOn = false;
    // gain staging (refinement pass): engine-bus compressor envelope, 9 kHz low-pass biquad
    float m_compEnv = 0.0f, m_lpZ1 = 0.0f, m_lpZ2 = 0.0f;
    Bank m_on, m_off, m_int;
    GrainVoice m_vOn, m_vOff, m_vInt;

    // smoothed controls
    float m_rpm = 900.0f, m_thr = 0.0f, m_gain = 0.0f, m_speed = 0.0f, m_cockpit = 0.0f, m_slip = 0.0f, m_paved = 1.0f, m_ground = 1.0f;
    int m_gear = 0;
    float m_cut = 0.0f;          // ignition cut left (s) during an upshift
    float m_peakThr = 0.0f, m_popTime = 0.0f, m_pop = 0.0f, m_popLp = 0.0f, m_popThump = 0.0f, m_thumpPhase = 0.0f;
    // filter states
    float m_hpLoad = 0.0f, m_lpOff = 0.0f, m_cab1 = 0.0f, m_cab2 = 0.0f, m_cabB = 0.0f, m_intLp = 0.0f;
    float m_road1 = 0.0f, m_road2 = 0.0f, m_grass1 = 0.0f, m_grassHp = 0.0f, m_grassEnv = 0.0f, m_wind1 = 0.0f, m_wind2 = 0.0f;
    float m_sq[2][2] = {{0, 0}, {0, 0}}, m_sqWob = 0.0f;
    std::mt19937 m_rng{1234};
};

// Offline soundtrack for --record / --engine-sweep: one control frame per video frame
bool renderEngineTrack(const std::vector<EngineControl>& frames, float fps, const std::string& assetDir, const std::string& wavPath);

} // namespace sv::audio
