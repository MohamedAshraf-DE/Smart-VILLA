#include "audio/Audio.h"
#include "audio/EngineSound.h"

#include "core/Log.h"
#include "core/Paths.h"

#include <windows.h>
#include <mmsystem.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <mutex>
#include <random>
#include <thread>
#include <vector>

namespace sv::audio {

namespace {
constexpr int kRate = 44100, kFrames = 1024, kBuffers = 4;
constexpr float kPi = 3.14159265f;

struct Voice { const std::vector<float>* data = nullptr; size_t pos = 0; float gain = 1.0f; };

struct State {
    HWAVEOUT dev = nullptr;
    HANDLE event = nullptr;
    std::array<WAVEHDR, kBuffers> hdr{};
    std::array<std::vector<short>, kBuffers> buf;
    std::thread thread;
    std::atomic<bool> running{false};
    std::mutex lock;
    std::vector<Voice> voices;
    std::array<std::vector<float>, static_cast<size_t>(Sfx::Count)> sfx;
    std::atomic<float> engineTarget{0.0f}, rpm{800.0f}, load{0.0f}, water{0.0f}, speed{0.0f};
    EngineSound sampled;   // Phase 6: the granular recorded V8 (falls back to the synthesis below)
    EngineControl vehicle; // Phase 6 hotfix: telemetry for it (under lock)
    float engineGain = 0.0f, waterGain = 0.0f, phase = 0.0f, lp = 0.0f, wl1 = 0.0f, wl2 = 0.0f;
    std::mt19937 rng{7};
};
State* g = nullptr;

float noise(std::mt19937& r) { return std::uniform_real_distribution<float>(-1.0f, 1.0f)(r); }

// --- one-shot synthesis -------------------------------------------------------------
std::vector<float> synth(Sfx s) {
    std::mt19937 r(static_cast<unsigned>(s) * 977u + 3u);
    auto len = [](float sec) { return static_cast<size_t>(sec * kRate); };
    std::vector<float> o;
    auto click = [&](size_t at, float amp, float freq) {   // a short metallic tick
        for (size_t i = 0; i < len(0.012f) && at + i < o.size(); ++i) {
            float t = i / static_cast<float>(kRate);
            o[at + i] += amp * std::exp(-t * 400.0f) * (std::sin(2 * kPi * freq * t) + 0.5f * noise(r));
        }
    };
    auto rumble = [&](float sec, float amp, float cutoff, float attack, float decay) {   // low-passed noise
        float y = 0.0f, a = 1.0f - std::exp(-2 * kPi * cutoff / kRate);
        for (size_t i = 0; i < o.size() && i < len(sec); ++i) {
            float t = i / static_cast<float>(kRate);
            float env = std::min(1.0f, t / attack) * std::exp(-std::max(0.0f, t - attack) * decay);
            y += a * (noise(r) - y);
            o[i] += amp * env * y;
        }
    };
    switch (s) {
        case Sfx::Click:
            o.assign(len(0.05f), 0.0f);
            click(0, 0.35f, 2400.0f);
            break;
        case Sfx::DoorOpen:
            o.assign(len(0.9f), 0.0f);
            click(0, 0.4f, 1800.0f);              // latch
            click(len(0.05f), 0.25f, 1300.0f);
            rumble(0.9f, 0.5f, 420.0f, 0.25f, 4.0f);   // air + hinge
            break;
        case Sfx::DoorClose:
            o.assign(len(0.5f), 0.0f);
            for (size_t i = 0; i < o.size(); ++i) {   // thud of the leaf on the stop
                float t = i / static_cast<float>(kRate);
                o[i] += 0.7f * std::exp(-t * 22.0f) * std::sin(2 * kPi * 85.0f * t);
            }
            click(len(0.01f), 0.45f, 1600.0f);
            break;
        case Sfx::SlideOpen:
        case Sfx::SlideClose:
            o.assign(len(1.8f), 0.0f);
            rumble(1.8f, 0.45f, 260.0f, 0.3f, 1.6f);   // rollers on the track
            click(s == Sfx::SlideClose ? len(1.6f) : 0, 0.3f, 1100.0f);
            break;
        case Sfx::GateMotor:
            o.assign(len(4.0f), 0.0f);
            for (size_t i = 0; i < o.size(); ++i) {
                float t = i / static_cast<float>(kRate);
                float env = std::min(1.0f, t * 4.0f) * std::min(1.0f, (4.0f - t) * 3.0f);
                o[i] += 0.18f * env * (std::sin(2 * kPi * 100.0f * t) + 0.4f * std::sin(2 * kPi * 200.0f * t) + 0.2f * std::sin(2 * kPi * 300.0f * t));
            }
            rumble(4.0f, 0.25f, 300.0f, 0.3f, 0.2f);
            break;
        case Sfx::CarDoor:
            o.assign(len(0.45f), 0.0f);
            for (size_t i = 0; i < o.size(); ++i) {
                float t = i / static_cast<float>(kRate);
                o[i] += 0.8f * std::exp(-t * 18.0f) * std::sin(2 * kPi * 62.0f * t) + 0.25f * std::exp(-t * 60.0f) * noise(r);
            }
            break;
        case Sfx::EngineStart:
            o.assign(len(1.2f), 0.0f);
            for (size_t i = 0; i < o.size(); ++i) {   // starter whine into the first firing
                float t = i / static_cast<float>(kRate);
                float f = t < 0.5f ? 180.0f + 60.0f * t : 55.0f + 40.0f * std::exp(-(t - 0.5f) * 3.0f);
                float env = t < 0.5f ? 0.15f : 0.5f * std::exp(-(t - 0.5f) * 2.5f);
                o[i] += env * std::sin(2 * kPi * f * t) * (t < 0.5f ? 1.0f : (0.6f + 0.4f * noise(r)));
            }
            break;
        case Sfx::Beep:
            o.assign(len(0.18f), 0.0f);
            for (size_t i = 0; i < o.size(); ++i) {
                float t = i / static_cast<float>(kRate);
                o[i] += 0.15f * std::min(1.0f, t * 200.0f) * std::exp(-t * 12.0f) * std::sin(2 * kPi * 1760.0f * t);
            }
            break;
        default: break;
    }
    return o;
}

void mix(short* out) {
    std::array<float, kFrames * 2> acc{};
    {
        std::lock_guard<std::mutex> l(g->lock);
        for (Voice& v : g->voices) {
            for (int i = 0; i < kFrames && v.pos < v.data->size(); ++i, ++v.pos) {
                float s = (*v.data)[v.pos] * v.gain;
                acc[2 * i] += s;
                acc[2 * i + 1] += s;
            }
        }
        g->voices.erase(std::remove_if(g->voices.begin(), g->voices.end(), [](const Voice& v) { return v.pos >= v.data->size(); }),
                        g->voices.end());
    }
    // engine: V8 firing frequency with harmonics; brightness and roughness follow the load
    const float rpm = g->rpm.load(), load = g->load.load(), target = g->engineTarget.load(), wt = g->water.load();
    const float fire = rpm / 60.0f * 4.0f;
    const bool sampled = g->sampled.loaded();
    if (sampled) {
        EngineControl c;
        { std::lock_guard<std::mutex> l(g->lock); c = g->vehicle; }
        c.on = target > 0.5f; c.rpm = rpm; c.throttle = load; c.speed = g->speed.load();
        g->sampled.render(acc.data(), kFrames, c);
    }
    for (int i = 0; i < kFrames; ++i) {
        g->engineGain += ((sampled ? 0.0f : target) - g->engineGain) * 0.0004f;
        g->waterGain += (wt - g->waterGain) * 0.0004f;
        float e = 0.0f;
        if (g->engineGain > 1e-4f) {
            g->phase += fire / kRate;
            if (g->phase > 1.0f) g->phase -= 1.0f;
            float p = 2 * kPi * g->phase;
            float bright = 0.25f + 0.6f * load;
            e = std::sin(p * 0.5f) * 0.9f + std::sin(p) * 0.7f + bright * std::sin(2 * p) * 0.45f + bright * std::sin(3 * p) * 0.2f;
            float n = noise(g->rng);
            g->lp += 0.08f * (n - g->lp);
            e *= 0.75f + 0.25f * g->lp * (2.0f + 3.0f * load);
            e *= 0.16f * g->engineGain * (0.55f + 0.45f * load);
        }
        float w = 0.0f;
        if (g->waterGain > 1e-4f) {   // band-limited hiss: difference of two low-passes
            float n = noise(g->rng);
            g->wl1 += 0.35f * (n - g->wl1);
            g->wl2 += 0.04f * (n - g->wl2);
            w = (g->wl1 - g->wl2) * 0.28f * g->waterGain;
        }
        acc[2 * i] += e + w;
        acc[2 * i + 1] += e * 0.96f + w * 1.03f;
    }
    // master: soft knee above -3 dBFS instead of a hard clip (refinement pass)
    for (int i = 0; i < kFrames * 2; ++i) {
        float x = acc[i], ax = std::abs(x);
        if (ax > 0.7f) x = std::copysign(0.7f + 0.3f * std::tanh((ax - 0.7f) / 0.3f), x);
        out[i] = static_cast<short>(x * 32000.0f);
    }
}

void threadMain() {
    while (g->running) {
        for (int b = 0; b < kBuffers; ++b) {
            WAVEHDR& h = g->hdr[b];
            if (!(h.dwFlags & WHDR_DONE) && (h.dwFlags & WHDR_PREPARED)) continue;
            mix(g->buf[b].data());
            h.dwFlags &= ~WHDR_DONE;
            waveOutWrite(g->dev, &h, sizeof(WAVEHDR));
        }
        WaitForSingleObject(g->event, 50);
    }
}
} // namespace

bool init() {
    if (g) return true;
    g = new State();
    g->sampled.load(paths::asset("audio"));
    WAVEFORMATEX fmt{};
    fmt.wFormatTag = WAVE_FORMAT_PCM;
    fmt.nChannels = 2;
    fmt.nSamplesPerSec = kRate;
    fmt.wBitsPerSample = 16;
    fmt.nBlockAlign = 4;
    fmt.nAvgBytesPerSec = kRate * 4;
    g->event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (waveOutOpen(&g->dev, WAVE_MAPPER, &fmt, reinterpret_cast<DWORD_PTR>(g->event), 0, CALLBACK_EVENT) != MMSYSERR_NOERROR) {
        LOG_WARN("audio: no output device, running silent");
        CloseHandle(g->event);
        delete g;
        g = nullptr;
        return false;
    }
    for (size_t i = 0; i < g->sfx.size(); ++i) g->sfx[i] = synth(static_cast<Sfx>(i));
    for (int b = 0; b < kBuffers; ++b) {
        g->buf[b].assign(kFrames * 2, 0);
        WAVEHDR& h = g->hdr[b];
        h.lpData = reinterpret_cast<LPSTR>(g->buf[b].data());
        h.dwBufferLength = kFrames * 4;
        waveOutPrepareHeader(g->dev, &h, sizeof(WAVEHDR));
        h.dwFlags |= WHDR_DONE;
    }
    g->running = true;
    g->thread = std::thread(threadMain);
    LOG_INFO("audio: waveOut 44.1 kHz stereo, %d synthesised effects", static_cast<int>(Sfx::Count));
    return true;
}

void shutdown() {
    if (!g) return;
    g->running = false;
    SetEvent(g->event);
    if (g->thread.joinable()) g->thread.join();
    waveOutReset(g->dev);
    for (WAVEHDR& h : g->hdr) waveOutUnprepareHeader(g->dev, &h, sizeof(WAVEHDR));
    waveOutClose(g->dev);
    CloseHandle(g->event);
    delete g;
    g = nullptr;
}

bool active() { return g != nullptr; }

void play(Sfx s, float gain) {
    if (!g) return;
    std::lock_guard<std::mutex> l(g->lock);
    if (s == Sfx::EngineStart && g->sampled.hasStart()) return;   // the recorded start plays in the engine
    if (g->voices.size() < 16) g->voices.push_back({&g->sfx[static_cast<size_t>(s)], 0, gain});
}

void setEngine(bool on, float rpm, float load, float speed) {
    if (!g) return;
    g->engineTarget = on ? 1.0f : 0.0f;
    g->rpm = std::clamp(rpm, 500.0f, 7500.0f);
    g->load = std::clamp(load, 0.0f, 1.0f);
    g->speed = std::abs(speed);
}

void setVehicle(const EngineControl& c) {
    if (!g) return;
    setEngine(c.on, c.rpm, c.throttle, c.speed);
    std::lock_guard<std::mutex> l(g->lock);
    g->vehicle = c;
}

void setWater(float gain) {
    if (g) g->water = std::clamp(gain, 0.0f, 1.0f);
}

} // namespace sv::audio
