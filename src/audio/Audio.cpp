#include "audio/Audio.h"
#include "audio/EngineSound.h"
#include "audio/Music.h"

#include "core/Log.h"
#include "core/Paths.h"

#include <windows.h>
#include <mmsystem.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cwctype>
#include <filesystem>
#include <fstream>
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
    float duck = 1.0f;   // Phase 7: vehicle sounds under the car music
    // Phase 7: rain (procedural): controls, smoothed values, filters, drop voices
    std::atomic<float> rain{0.0f}, rainIndoor{0.0f}, rainCar{0.0f};
    float rI = 0.0f, rIn = 0.0f, rC = 0.0f;
    float rHp[2] = {0, 0}, rLp[2] = {0, 0}, rRum = 0.0f, rMf[2] = {0, 0};
    struct Drop { float amp = 0, phase = 0, freq = 0, decay = 0, pan = 0.5f; } drops[24];
    std::mt19937 rng{7};
    // Phase 9.1: the cinematic's balance and the wind in the trees
    std::atomic<float> sceneDuck{0.0f}, wind{0.0f};
    float sD = 0.0f, wG = 0.0f, wT = 0.0f, wL[2] = {0, 0}, wH[2] = {0, 0}, wL2[2] = {0, 0}, wGust[2] = {0, 0};
    std::vector<short> offline;   // recordings: everything mixed so far
    size_t blocks = 0;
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
        case Sfx::Impact:   // low body thump, panel ring and a burst of crunch
            o.assign(len(0.9f), 0.0f);
            for (size_t i = 0; i < o.size(); ++i) {
                float t = i / static_cast<float>(kRate);
                o[i] += 0.9f * std::exp(-t * 14.0f) * std::sin(2 * kPi * (48.0f + 30.0f * std::exp(-t * 20.0f)) * t);
                o[i] += 0.22f * std::exp(-t * 6.0f) * (std::sin(2 * kPi * 433.0f * t) + 0.7f * std::sin(2 * kPi * 711.0f * t + 1.3f) +
                                                        0.5f * std::sin(2 * kPi * 1187.0f * t + 0.4f));
            }
            rumble(0.35f, 0.9f, 2600.0f, 0.002f, 18.0f);
            break;
        case Sfx::Scrape:   // metal on metal: band-limited noise with a rough, warbling tone
            o.assign(len(0.28f), 0.0f);
            rumble(0.28f, 0.6f, 3800.0f, 0.02f, 3.0f);
            for (size_t i = 0; i < o.size(); ++i) {
                float t = i / static_cast<float>(kRate);
                float env = std::min(1.0f, t / 0.02f) * std::min(1.0f, (0.28f - t) / 0.06f);
                o[i] += 0.12f * env * std::sin(2 * kPi * (1900.0f + 300.0f * std::sin(2 * kPi * 23.0f * t)) * t) * (0.6f + 0.4f * noise(r));
            }
            break;
        case Sfx::Nitro: {  // a rising whoosh
            o.assign(len(1.1f), 0.0f);
            float y = 0.0f;
            for (size_t i = 0; i < o.size(); ++i) {
                float t = i / static_cast<float>(kRate);
                float cutoff = 300.0f + 2600.0f * std::min(1.0f, t / 0.5f);
                float a = 1.0f - std::exp(-2 * kPi * cutoff / kRate);
                y += a * (noise(r) - y);
                float env = std::min(1.0f, t / 0.08f) * std::exp(-std::max(0.0f, t - 0.35f) * 4.0f);
                o[i] += 0.55f * env * y;
            }
            break;
        }
        case Sfx::Pop:      // an exhaust backfire: a sharp low crack
            o.assign(len(0.18f), 0.0f);
            for (size_t i = 0; i < o.size(); ++i) {
                float t = i / static_cast<float>(kRate);
                o[i] += 0.8f * std::exp(-t * 45.0f) * (std::sin(2 * kPi * 95.0f * t) + 0.8f * noise(r) * std::exp(-t * 90.0f));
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
    std::array<float, kFrames * 2> veh{};   // Phase 7: the vehicle bus, ducked under the car music
    if (sampled) {
        EngineControl c;
        { std::lock_guard<std::mutex> l(g->lock); c = g->vehicle; }
        c.on = target > 0.5f; c.rpm = rpm; c.throttle = load; c.speed = g->speed.load();
        g->sampled.render(veh.data(), kFrames, c);
    }
    // Phase 7: music has priority: engine, tyres and wind go ~4.5 dB under it (acceleration
    // and shifts stay audible), and come back smoothly over ~1 s when it stops
    const float musicLevel = music::mix(acc.data(), kFrames);
    const float duckTarget = 1.0f - 0.40f * std::clamp(musicLevel, 0.0f, 1.0f);
    for (int i = 0; i < kFrames; ++i) {
        g->duck += (duckTarget - g->duck) * 0.00006f;
        g->sD += (g->sceneDuck.load(std::memory_order_relaxed) - g->sD) * 0.000025f;   // ~1 s
        const float under = g->duck * (1.0f - 0.62f * g->sD);   // the engine stays real, but under the voice
        acc[2 * i] += veh[2 * i] * under;
        acc[2 * i + 1] += veh[2 * i + 1] * under;
    }
    // Phase 9.1: wind through a conifer forest: a band of noise (~180-900 Hz) whose level and
    // brightness drift with slow, independent gusts on each side, and a faint low breath below it
    if (g->wG > 1e-4f || g->wind.load() > 0.0f) {
        const float tW = g->wind.load();
        for (int i = 0; i < kFrames; ++i) {
            g->wG += (tW - g->wG) * 0.000015f;   // ~1.5 s
            g->wT += 1.0f / kRate;
            if (g->wT > 4000.0f) g->wT = 0.0f;
            for (int c = 0; c < 2; ++c) {
                if ((i & 63) == 0) {
                    const float t = g->wT + c * 11.3f;
                    g->wGust[c] = 0.55f + 0.25f * std::sin(t * 0.43f) + 0.16f * std::sin(t * 0.97f + 1.7f) + 0.10f * std::sin(t * 2.3f + 0.6f);
                }
                const float gust = std::max(g->wGust[c], 0.05f), n = noise(g->rng);
                g->wL[c] += (0.045f + 0.075f * gust) * (n - g->wL[c]);
                g->wH[c] += 0.022f * (g->wL[c] - g->wH[c]);
                g->wL2[c] += 0.010f * (n - g->wL2[c]);
                acc[2 * i + c] += ((g->wL[c] - g->wH[c]) * gust * 0.62f + g->wL2[c] * 0.22f) * 0.30f * g->wG;
            }
        }
    }
    // Phase 7: rain. A broadband sheet (band-passed noise, decorrelated left / right), a
    // low rumble, and individual drop impacts (short decaying resonances 1.5-6 kHz at
    // ~350/s in heavy rain). Under a roof it is muffled (low-pass towards 650 Hz, -9 dB);
    // in the car the roof patter is closer and duller.
    {
        const float tI = g->rain.load(), tIn = g->rainIndoor.load(), tC = g->rainCar.load();
        std::uniform_real_distribution<float> U(0.0f, 1.0f);
        const float aHp = 1.0f - std::exp(-2 * kPi * 500.0f / kRate), aLp = 1.0f - std::exp(-2 * kPi * 7000.0f / kRate);
        const float aRum = 1.0f - std::exp(-2 * kPi * 160.0f / kRate);
        for (int i = 0; i < kFrames; ++i) {
            g->rI += (tI - g->rI) * 0.00003f;
            g->rIn += (tIn - g->rIn) * 0.0002f;
            g->rC += (tC - g->rC) * 0.0002f;
            if (g->rI < 1e-4f) continue;
            float y[2];
            for (int c = 0; c < 2; ++c) {
                float n = noise(g->rng);
                g->rLp[c] += aLp * (n - g->rLp[c]);
                g->rHp[c] += aHp * (g->rLp[c] - g->rHp[c]);
                y[c] = (g->rLp[c] - g->rHp[c]) * 0.11f;
            }
            g->rRum += aRum * (noise(g->rng) - g->rRum);
            float rum = g->rRum * 0.35f;
            // drops
            float rate = (120.0f + 230.0f * g->rI) * (1.0f + 0.8f * g->rC);
            if (U(g->rng) < rate / kRate)
                for (auto& d : g->drops)
                    if (d.amp < 1e-4f) {
                        d.amp = 0.03f + 0.09f * U(g->rng) * U(g->rng);
                        d.freq = (1500.0f + 4500.0f * U(g->rng)) * (1.0f - 0.5f * g->rC);
                        d.decay = std::exp(-1.0f / ((0.002f + 0.004f * U(g->rng)) * kRate));
                        d.phase = 0.0f;
                        d.pan = U(g->rng);
                        break;
                    }
            for (auto& d : g->drops) {
                if (d.amp < 1e-4f) continue;
                d.phase += d.freq / kRate;
                float v = std::sin(2 * kPi * d.phase) * d.amp;
                d.amp *= d.decay;
                y[0] += v * (1.0f - d.pan);
                y[1] += v * d.pan;
            }
            float muffle = std::max(g->rIn, 0.75f * g->rC);
            float cut = 9000.0f * std::pow(650.0f / 9000.0f, muffle);
            float am = 1.0f - std::exp(-2 * kPi * cut / kRate);
            float gain = g->rI * (1.0f - 0.65f * g->rIn) * (0.75f + 0.25f * g->duck) * (1.0f - 0.45f * g->sD);
            for (int c = 0; c < 2; ++c) {
                g->rMf[c] += am * (y[c] + rum - g->rMf[c]);
                acc[2 * i + c] += g->rMf[c] * gain;
            }
        }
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

// Phase 9.1: the user's own recording for the arrival at the town sign: an audio file named after
// the letter in the project folder, in Music or in Downloads. Local only, never in the repository.
std::wstring findNarration() {
    namespace fs = std::filesystem;
    std::vector<fs::path> places = {fs::path(paths::root()), fs::path(paths::root()) / "Music"};
    wchar_t home[MAX_PATH] = {};
    if (GetEnvironmentVariableW(L"USERPROFILE", home, MAX_PATH) > 0) places.push_back(fs::path(home) / L"Downloads");
    for (const fs::path& dir : places) {
        std::error_code ec;
        for (fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
            std::wstring ext = it->path().extension().wstring(), name = it->path().stem().wstring();
            for (wchar_t& c : ext) c = static_cast<wchar_t>(std::towlower(c));
            for (wchar_t& c : name) c = static_cast<wchar_t>(std::towlower(c));
            if (ext != L".mp3" && ext != L".m4a" && ext != L".wav" && ext != L".wma") continue;
            const auto has = [&](const wchar_t* w) { return name.find(w) != std::wstring::npos; };
            if (has(L"restless dreams") || (has(L"silent hill") && has(L"letter"))) return it->path().wstring();
        }
    }
    return {};
}

void prepare() {   // everything but the device
    g = new State();
    g->sampled.load(paths::asset("audio"));
    const std::wstring narration = findNarration();
    LOG_INFO("audio: narration for the Silent Hill arrival %s", narration.empty() ? "not found (the sequence plays without it)" : "found, starts at 102.0 s");
    music::init(paths::root() + "Music", narration, kNarrationStart);   // Phase 7: the user's local tracks (optional)
    for (size_t i = 0; i < g->sfx.size(); ++i) g->sfx[i] = synth(static_cast<Sfx>(i));
}
} // namespace

bool initOffline() {
    if (g) return true;
    prepare();
    return true;
}

void renderOffline(double until) {
    if (!g || g->dev) return;
    while (static_cast<double>((g->blocks + 1) * kFrames) / kRate <= until) {
        music::waitDecoded(kFrames);
        const size_t at = g->offline.size();
        g->offline.resize(at + kFrames * 2);
        mix(g->offline.data() + at);
        ++g->blocks;
    }
}

bool writeOffline(const std::string& path) {
    if (!g || g->offline.empty()) return false;
    std::ofstream f(path, std::ios::binary);
    if (!f) return false;
    auto u32 = [&](uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
    auto u16 = [&](uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
    const uint32_t bytes = static_cast<uint32_t>(g->offline.size() * 2);
    f.write("RIFF", 4); u32(36 + bytes); f.write("WAVE", 4);
    f.write("fmt ", 4); u32(16); u16(1); u16(2); u32(kRate); u32(kRate * 4); u16(4); u16(16);
    f.write("data", 4); u32(bytes);
    f.write(reinterpret_cast<const char*>(g->offline.data()), bytes);
    int peak = 0;
    for (short v : g->offline) peak = std::max(peak, std::abs(static_cast<int>(v)));
    LOG_INFO("soundtrack: %.1f s written, peak %.2f of full scale", g->offline.size() / 2.0 / kRate, peak / 32767.0);
    return true;
}

bool init() {
    if (g) return true;
    prepare();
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
        music::shutdown();
        CloseHandle(g->event);
        delete g;
        g = nullptr;
        return false;
    }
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
    music::shutdown();
    if (!g->dev) {   // offline mixer: no thread, no device
        delete g;
        g = nullptr;
        return;
    }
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

int musicTrackCount() { return music::trackCount(); }
std::string musicTrackTitle(int t) { return music::title(t); }
void radioSet(bool on) { music::radioSet(on); }
bool radioOn() { return music::radioOn(); }
void radioPlace(float gain, float pan, float muffle) { music::radioPlace(gain, pan, muffle); }
void carMusicSelect(int t) { music::carSelect(t); }
void carMusicToggle() { music::carToggle(); }
void carMusicPause(bool p, float fade) { music::carPause(p, fade); }
bool carMusicPlaying() { return music::carPlaying(); }
int carMusicTrack() { return music::carTrack(); }
double carMusicPosition() { return music::carPosition(); }
void carMusicListener(float present, float cabin) { music::carListener(present, cabin); }
void setRain(float intensity, float indoor, float inCar) {
    if (!g) return;
    g->rain = std::clamp(intensity, 0.0f, 1.0f);
    g->rainIndoor = std::clamp(indoor, 0.0f, 1.0f);
    g->rainCar = std::clamp(inCar, 0.0f, 1.0f);
}
bool narrationAvailable() { return music::narrationAvailable(); }
void narrationCue() { music::narrationCue(); }
void narrationPlay() { music::narrationPlay(); }
void narrationStop(float fade) { music::narrationStop(fade); }
bool narrationPlaying() { return music::narrationPlaying(); }
double narrationTime() { return music::narrationTime(); }
void setScene(float duck, float wind) {
    if (!g) return;
    g->sceneDuck = std::clamp(duck, 0.0f, 1.45f);
    g->wind = std::clamp(wind, 0.0f, 1.0f);
}
void update() { music::update(); }

} // namespace sv::audio
