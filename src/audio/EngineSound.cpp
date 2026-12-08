#include "audio/EngineSound.h"

#include "core/Log.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <sstream>

namespace sv::audio {

namespace {
constexpr float kPi = 3.14159265f;
constexpr int kRate = 44100;

// minimal RIFF reader: 16-bit PCM mono at 44.1 kHz (what build_engine_layers.py writes)
bool readWav(const std::string& path, std::vector<float>& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    char riff[12];
    if (!f.read(riff, 12) || std::memcmp(riff, "RIFF", 4) != 0 || std::memcmp(riff + 8, "WAVE", 4) != 0) return false;
    uint16_t fmt = 0, channels = 0, bits = 0;
    uint32_t rate = 0;
    for (char id[4]; f.read(id, 4);) {
        uint32_t size = 0;
        f.read(reinterpret_cast<char*>(&size), 4);
        if (std::memcmp(id, "fmt ", 4) == 0) {
            std::vector<char> b(size);
            f.read(b.data(), size);
            std::memcpy(&fmt, b.data(), 2); std::memcpy(&channels, b.data() + 2, 2);
            std::memcpy(&rate, b.data() + 4, 4); std::memcpy(&bits, b.data() + 14, 2);
        } else if (std::memcmp(id, "data", 4) == 0) {
            if (fmt != 1 || channels != 1 || bits != 16 || rate != kRate) return false;
            std::vector<int16_t> s(size / 2);
            f.read(reinterpret_cast<char*>(s.data()), size);
            out.resize(s.size());
            for (size_t i = 0; i < s.size(); ++i) out[i] = s[i] / 32768.0f;
            return true;
        } else {
            f.seekg(size + (size & 1), std::ios::cur);
        }
    }
    return false;
}

// circular windowed-sinc low pass (the loops are seamless, so the filter wraps)
std::vector<float> lowpass(const std::vector<float>& x, float cutoff /* fraction of the sample rate */) {
    const int taps = 63, h = taps / 2;
    std::vector<float> k(taps);
    float sum = 0.0f;
    for (int i = 0; i < taps; ++i) {
        float n = static_cast<float>(i - h);
        float sinc = n == 0.0f ? 2.0f * cutoff : std::sin(2.0f * kPi * cutoff * n) / (kPi * n);
        float win = 0.42f - 0.5f * std::cos(2.0f * kPi * i / (taps - 1)) + 0.08f * std::cos(4.0f * kPi * i / (taps - 1));   // Blackman
        k[i] = sinc * win;
        sum += k[i];
    }
    for (float& v : k) v /= sum;
    const int n = static_cast<int>(x.size());
    std::vector<float> y(x.size());
    for (int i = 0; i < n; ++i) {
        float a = 0.0f;
        for (int j = 0; j < taps; ++j) a += k[j] * x[((i + j - h) % n + n) % n];
        y[i] = a;
    }
    return y;
}

float sample(const std::vector<float>& v, double pos) {
    const size_t n = v.size();
    size_t i = static_cast<size_t>(pos);
    float a = static_cast<float>(pos - static_cast<double>(i));
    return v[i % n] * (1.0f - a) + v[(i + 1) % n] * a;
}

float smoothstep(float a, float b, float x) {
    float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}
} // namespace

bool EngineSound::load(const std::string& dir) {
    std::ifstream idx(dir + "/amg_v8_layers.txt");
    if (!idx) { LOG_WARN("engine sound: %s/amg_v8_layers.txt not found, using the synthesised engine", dir.c_str()); return false; }
    for (std::string line; std::getline(idx, line);) {
        if (line.empty() || line[0] == '#') continue;
        std::istringstream ss(line);
        Layer l;
        float rms = 0.0f, secs = 0.0f;
        if (!(ss >> l.name >> l.refRpm >> l.load >> rms >> secs)) continue;
        if (!readWav(dir + "/amg_v8_" + l.name + ".wav", l.raw) || l.raw.size() < 1000) {
            LOG_WARN("engine sound: cannot read amg_v8_%s.wav", l.name.c_str());
            continue;
        }
        l.soft = lowpass(l.raw, 0.15f);   // 6.6 kHz: alias-free up to ~3.3x
        int at = static_cast<int>(m_layers.size());
        if (l.name == "idle") m_idle = at;
        else if (l.name == "idle_hi") m_idleHi = at;
        else if (l.name == "cruise") m_cruise = at;
        else if (l.name == "load") m_load = at;
        m_layers.push_back(std::move(l));
    }
    if (m_idle < 0 || m_idleHi < 0 || m_cruise < 0 || m_load < 0) {
        LOG_WARN("engine sound: incomplete layer set, using the synthesised engine");
        m_layers.clear();
        return false;
    }
    // start the loops at different points so they never line up
    for (size_t i = 0; i < m_layers.size(); ++i) m_layers[i].pos = 0.37 * static_cast<double>(i) * static_cast<double>(m_layers[i].raw.size());
    LOG_INFO("engine sound: %d sampled layers (AMG V8, Freesound 505321, CC0)", static_cast<int>(m_layers.size()));
    return true;
}

void EngineSound::render(float* out, int frames, const EngineControl& c) {
    if (!loaded()) return;
    std::uniform_real_distribution<float> uni(-1.0f, 1.0f), u01(0.0f, 1.0f);
    const float dt = 1.0f / kRate;
    for (int s = 0; s < frames; ++s) {
        // --- control smoothing (the game updates at 60 Hz; this removes the steps)
        m_gain += ((c.on ? 1.0f : 0.0f) - m_gain) * (c.on ? 0.0006f : 0.00025f);
        m_rpm += (std::clamp(c.rpm, 600.0f, 7200.0f) - m_rpm) * 0.0018f;     // ~13 ms
        float thrTarget = std::clamp(c.throttle, 0.0f, 1.0f);
        m_thr += (thrTarget - m_thr) * (thrTarget > m_thr ? 0.0006f : 0.00018f);   // 40 ms attack, 125 ms release
        m_speed += (std::abs(c.speed) - m_speed) * 0.0002f;
        if (m_gain < 1e-4f && !c.on) continue;

        // --- overrun pops: a lift-off from a real throttle above ~3,000 rpm
        m_peakThr = std::max(m_peakThr * (1.0f - 0.6f * dt), m_thr);
        if (m_peakThr > 0.55f && thrTarget < 0.05f && m_rpm > 3000.0f && m_popTime <= 0.0f) {
            m_popTime = 0.45f + 0.5f * u01(m_rng) * std::min(1.0f, (m_rpm - 3000.0f) / 2500.0f);
            m_peakThr = 0.0f;
        }
        if (thrTarget > 0.1f) m_popTime = 0.0f;

        // --- the sampled layers
        const float R = m_rpm, L = m_thr;
        float v[4] = {0, 0, 0, 0};
        for (int i = 0; i < 4; ++i) {
            Layer& l = m_layers[i];
            double rate = R / l.refRpm;
            float soft = smoothstep(1.4f, 2.2f, static_cast<float>(rate));
            v[i] = sample(l.raw, l.pos) * (1.0f - soft) + sample(l.soft, l.pos) * soft;
            l.pos += rate;
            const double n = static_cast<double>(l.raw.size());
            if (l.pos >= n) l.pos -= n;
        }
        // off-load chain idle (889) -> raised idle (1136) -> cruise (2031): equal power in log rpm
        auto xf = [&](int a, int b) {
            float t = std::clamp((std::log(R) - std::log(m_layers[a].refRpm)) / (std::log(m_layers[b].refRpm) - std::log(m_layers[a].refRpm)), 0.0f, 1.0f);
            return std::pair{std::cos(t * kPi * 0.5f), std::sin(t * kPi * 0.5f)};
        };
        float off;
        if (R < m_layers[m_idleHi].refRpm) { auto [a, b] = xf(m_idle, m_idleHi); off = a * v[m_idle] + b * v[m_idleHi]; }
        else { auto [a, b] = xf(m_idleHi, m_cruise); off = a * v[m_idleHi] + b * v[m_cruise]; }
        // on-load: raised idle -> load layer
        auto [oa, ob] = xf(m_idleHi, m_load);
        float on = oa * v[m_idleHi] + ob * v[m_load];
        float lw = std::sqrt(L);
        float eng = off * (1.0f - lw) + on * lw;   // linear in sqrt(throttle): the load layer arrives early

        // order layer: firing frequency + half order, a little more of it as the loops stretch
        float fire = R / 15.0f;
        m_phase += fire * dt;
        if (m_phase > 2.0f) m_phase -= 2.0f;
        float p = 2.0f * kPi * m_phase;
        float order = std::sin(p) * 0.6f + std::sin(0.5f * p) * 0.5f + (0.2f + 0.4f * L) * std::sin(2.0f * p) * 0.35f;
        m_noiseLp += 0.1f * (uni(m_rng) - m_noiseLp);
        order *= 0.8f + 0.6f * m_noiseLp;
        float orderW = 0.10f + 0.30f * smoothstep(2500.0f, 6000.0f, R);

        // loudness: rises with rpm and throttle (the recording's level differences were normalised)
        float level = (0.30f + 0.70f * smoothstep(700.0f, 6500.0f, R)) * (0.55f + 0.45f * L);
        float e = (eng * (1.0f - orderW) + order * 0.35f * orderW) * level;

        // pops: short low-passed noise cracks with a body thump, random spacing ~60 ms
        if (m_popTime > 0.0f) {
            m_popTime -= dt;
            if (u01(m_rng) < dt / 0.06f) { m_pop = 0.4f + 0.6f * u01(m_rng); m_popThump = m_pop; m_thumpPhase = 0.0f; }
        }
        m_pop *= 0.9965f;       // ~6.5 ms decay
        m_popThump *= 0.9985f;  // ~15 ms
        m_popLp += 0.25f * (uni(m_rng) * m_pop - m_popLp);
        m_thumpPhase += 85.0f * dt;
        e += (m_popLp * 0.9f + std::sin(2.0f * kPi * m_thumpPhase) * m_popThump * 0.5f) * 0.45f;

        // road (tyre) roar and wind, both with speed
        float sp = std::clamp(m_speed / 40.0f, 0.0f, 1.5f);
        float n = uni(m_rng);
        m_road1 += 0.03f * (n - m_road1);
        m_road2 += 0.012f * (m_road1 - m_road2);
        m_wind += 0.2f * (n - m_wind);
        float road = m_road2 * 1.6f * sp + m_wind * 0.035f * sp * sp;

        float y = std::tanh(1.3f * (e * m_gain)) / 1.3f + road * m_gain;
        out[2 * s] += y;
        out[2 * s + 1] += y * 0.97f;
    }
}

bool renderEngineTrack(const std::vector<EngineControl>& frames, float fps, const std::string& assetDir, const std::string& wavPath) {
    EngineSound eng;
    if (!eng.load(assetDir) || frames.empty()) return false;
    const double perFrame = kRate / static_cast<double>(fps);
    std::vector<float> buf;
    double t = 0.0;
    size_t written = 0;
    for (const EngineControl& c : frames) {
        t += perFrame;
        size_t n = static_cast<size_t>(t) - written;
        size_t at = buf.size();
        buf.resize(at + 2 * n, 0.0f);
        eng.render(buf.data() + at, static_cast<int>(n), c);
        written += n;
    }
    float peak = 1e-6f;
    for (float v : buf) peak = std::max(peak, std::abs(v));
    const float norm = std::min(0.8f / peak, 2.5f);   // video soundtrack: peak at -2 dBFS (at most +8 dB)
    std::vector<int16_t> pcm(buf.size());
    for (size_t i = 0; i < buf.size(); ++i) pcm[i] = static_cast<int16_t>(std::clamp(buf[i] * norm, -1.0f, 1.0f) * 32767.0f);
    std::ofstream f(wavPath, std::ios::binary);
    if (!f) return false;
    auto u32 = [&](uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
    auto u16 = [&](uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
    const uint32_t bytes = static_cast<uint32_t>(pcm.size() * 2);
    f.write("RIFF", 4); u32(36 + bytes); f.write("WAVE", 4);
    f.write("fmt ", 4); u32(16); u16(1); u16(2); u32(kRate); u32(kRate * 4); u16(4); u16(16);
    f.write("data", 4); u32(bytes);
    f.write(reinterpret_cast<const char*>(pcm.data()), bytes);
    LOG_INFO("engine soundtrack: %.1f s written to %s", written / static_cast<double>(kRate), wavPath.c_str());
    return true;
}

} // namespace sv::audio
