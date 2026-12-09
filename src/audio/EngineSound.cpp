#include "audio/EngineSound.h"

#include "core/Log.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <sstream>

namespace sv::audio {

namespace {
constexpr float kPi = 3.14159265f;
constexpr int kRate = 44100;
constexpr int kRing = 1 << 15;   // > two cycles at 500 rpm (2 x 10,584 samples)

// minimal RIFF reader: 16-bit PCM mono at 44.1 kHz (what build_engine_grains.py writes)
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

float smoothstep(float a, float b, float x) {
    float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}
// one-pole low-pass coefficient for a cut-off frequency
float onePole(float hz) { return 1.0f - std::exp(-2.0f * kPi * hz / kRate); }
} // namespace

bool EngineSound::load(const std::string& dir) {
    std::ifstream idx(dir + "/v8_grains.txt");
    if (!idx || !readWav(dir + "/v8_grains.wav", m_pack) || m_pack.size() < 10000) {
        LOG_WARN("engine sound: %s/v8_grains.{wav,txt} not found, using the synthesised engine", dir.c_str());
        m_pack.clear();
        return false;
    }
    struct Raw { std::string bank; double centre; float rpm, period, rms; int seg; };
    std::vector<Raw> raw;
    for (std::string line; std::getline(idx, line);) {
        if (line.empty() || line[0] == '#') continue;
        std::istringstream ss(line);
        Raw r;
        if (ss >> r.bank >> r.centre >> r.rpm >> r.period >> r.rms >> r.seg) raw.push_back(r);
    }
    for (Bank* b : {&m_on, &m_off, &m_int}) {
        const char* name = b == &m_on ? "on" : b == &m_off ? "off" : "int";
        std::vector<const Raw*> rs;
        for (const Raw& r : raw)
            if (r.bank == name) rs.push_back(&r);
        for (size_t i = 0; i < rs.size(); ++i) {
            // the next cycle of the same recording, if it directly follows this one
            int next = -1;
            if (i + 1 < rs.size() && rs[i + 1]->seg == rs[i]->seg && rs[i + 1]->centre > rs[i]->centre &&
                rs[i + 1]->centre - rs[i]->centre < 1.5 * rs[i]->period)
                next = static_cast<int>(i + 1);
            b->marks.push_back({rs[i]->centre, rs[i]->rpm, rs[i]->period, std::max(rs[i]->rms, 1e-4f), next});
        }
        b->byRpm.resize(b->marks.size());
        for (size_t i = 0; i < b->byRpm.size(); ++i) b->byRpm[i] = static_cast<int>(i);
        std::sort(b->byRpm.begin(), b->byRpm.end(), [&](int x, int y) { return b->marks[x].rpm < b->marks[y].rpm; });
        if (b->marks.empty()) { LOG_WARN("engine sound: bank '%s' is empty", name); m_pack.clear(); return false; }
        // covered range: 3rd .. 97th percentile (a few stray cycles do not count)
        b->lo = b->marks[b->byRpm[b->byRpm.size() * 3 / 100]].rpm;
        b->hi = b->marks[b->byRpm[b->byRpm.size() * 97 / 100]].rpm;
    }
    // recorded engine start (optional)
    std::ifstream st(dir + "/v8_start.txt");
    for (std::string line; st && std::getline(st, line);) {
        if (line.empty() || line[0] == '#') continue;
        std::istringstream ss(line);
        if (ss >> m_startScale >> m_startCatch >> m_startHand >> m_startFade && !readWav(dir + "/v8_start.wav", m_start)) m_start.clear();
        break;
    }
    // decimated copy (4-sample means) for the alignment search
    m_pack4.resize(m_pack.size() / 4);
    for (size_t i = 0; i < m_pack4.size(); ++i)
        m_pack4[i] = 0.25f * (m_pack[4 * i] + m_pack[4 * i + 1] + m_pack[4 * i + 2] + m_pack[4 * i + 3]);
    unsigned seed = 11;
    for (GrainVoice* v : {&m_vOn, &m_vOff, &m_vInt}) {
        v->bank = v == &m_vOn ? &m_on : v == &m_vOff ? &m_off : &m_int;
        v->acc.assign(kRing, 0.0f);
        v->wsum.assign(kRing, 0.0f);
        v->rng.seed(seed += 101);
    }
    LOG_INFO("engine sound: granular V8, %d / %d / %d cycles (on %.0f-%.0f, off %.0f-%.0f, cabin %.0f-%.0f rpm), %.1f s of recordings",
             static_cast<int>(m_on.marks.size()), static_cast<int>(m_off.marks.size()), static_cast<int>(m_int.marks.size()),
             m_on.lo, m_on.hi, m_off.lo, m_off.hi, m_int.lo, m_int.hi, m_pack.size() / static_cast<double>(kRate));
    return true;
}

// WSOLA: offset of grain j's start (source samples) that best continues the previous grain.
// The previous grain's second half came from [c_p + o_p, c_p + o_p + P_p]; the new grain's
// first half is [c_j + d - P_j, c_j + d]. Search d over +-1/4 cycle on the 1/4-rate copy by
// normalised cross-correlation, then refine at full rate.
double EngineSound::align(int j, const GrainVoice& v) const {
    const Mark& p = v.bank->marks[v.prev];
    const Mark& m = v.bank->marks[j];
    const double ref = p.centre + v.prevOffset;           // start of the natural continuation
    const double cand = m.centre - m.period;              // start of the new grain's first half
    const int n4 = std::min(600, static_cast<int>(std::min(p.period, m.period) / 4));
    const int range4 = static_cast<int>(m.period / 16);   // +-1/4 cycle in 1/4-rate samples
    const int64_t size4 = static_cast<int64_t>(m_pack4.size());
    const int64_t r0 = static_cast<int64_t>(ref / 4);
    if (r0 < 0 || r0 + n4 >= size4 || n4 < 8) return 0.0;
    float rr = 0.0f;
    for (int i = 0; i < n4; ++i) rr += m_pack4[r0 + i] * m_pack4[r0 + i];
    double best = -2.0; int bestD = 0;
    for (int d = -range4; d <= range4; ++d) {
        int64_t c0 = static_cast<int64_t>(cand / 4) + d;
        if (c0 < 0 || c0 + n4 >= size4) continue;
        float xy = 0.0f, cc = 0.0f;
        for (int i = 0; i < n4; ++i) { float c = m_pack4[c0 + i]; xy += c * m_pack4[r0 + i]; cc += c * c; }
        double score = xy / std::sqrt(static_cast<double>(rr) * cc + 1e-12);
        if (score > best) { best = score; bestD = d; }
    }
    // refine +-3 samples at the full rate
    const int n = std::min(1200, 4 * n4);
    const int64_t size = static_cast<int64_t>(m_pack.size());
    const int64_t rf = static_cast<int64_t>(ref);
    double bestF = -2.0; int bestOff = 4 * bestD;
    for (int d = 4 * bestD - 3; d <= 4 * bestD + 3; ++d) {
        int64_t c0 = static_cast<int64_t>(cand) + d;
        if (c0 < 0 || c0 + n >= size || rf + n >= size) continue;
        float xy = 0.0f, cc = 0.0f, r2 = 0.0f;
        for (int i = 0; i < n; i += 2) { float c = m_pack[c0 + i], r = m_pack[rf + i]; xy += c * r; cc += c * c; r2 += r * r; }
        double score = xy / std::sqrt(static_cast<double>(r2) * cc + 1e-12);
        if (score > bestF) { bestF = score; bestOff = d; }
    }
    return bestOff;
}

void EngineSound::spawn(GrainVoice& v, float rpm) {
    const Bank& b = *v.bank;
    const float r = std::clamp(rpm, b.lo * 0.5f, b.hi * 1.6f);
    const double pOut = kRate * 120.0 / r;                // one engine cycle at the target rpm
    std::uniform_real_distribution<float> u01(0.0f, 1.0f);
    int j = -1;
    double off = 0.0;
    if (v.prev >= 0) {   // keep playing the recording while it matches the rpm
        int n = b.marks[v.prev].next;
        if (n >= 0 && std::abs(std::log(r / b.marks[n].rpm)) < 0.035f && u01(v.rng) < 0.92f) { j = n; off = v.prevOffset; }
    }
    if (j < 0) {   // one of the nearest recorded cycles, not one of the last few
        auto it = std::lower_bound(b.byRpm.begin(), b.byRpm.end(), r, [&](int i, float x) { return b.marks[i].rpm < x; });
        int hi = static_cast<int>(it - b.byRpm.begin()), lo = hi - 1;
        int cand[8], nc = 0;
        while (nc < 8 && (lo >= 0 || hi < static_cast<int>(b.byRpm.size()))) {
            bool takeLo = hi >= static_cast<int>(b.byRpm.size()) ||
                          (lo >= 0 && std::abs(std::log(r / b.marks[b.byRpm[lo]].rpm)) < std::abs(std::log(r / b.marks[b.byRpm[hi]].rpm)));
            cand[nc++] = takeLo ? b.byRpm[lo--] : b.byRpm[hi++];
        }
        int pick = cand[0];
        for (int tries = 0; tries < 6; ++tries) {
            int c = cand[std::uniform_int_distribution<int>(0, nc - 1)(v.rng)];
            if (std::find(v.recent.begin(), v.recent.end(), c) == v.recent.end()) { pick = c; break; }
        }
        j = pick;
        off = v.prev >= 0 ? align(j, v) : 0.0;
    }
    const Mark& m = b.marks[j];
    const double rate = m.period / pOut;                  // source samples per output sample (~1)
    const float g = 1.0f / m.rms;
    const int len = static_cast<int>(2.0 * pOut);
    const double s0 = m.centre + off - m.period;
    const double last = static_cast<double>(m_pack.size() - 2);
    for (int i = 0; i < len; ++i) {
        float w = 0.5f - 0.5f * std::cos(2.0f * kPi * (i + 0.5f) / len);
        double pos = std::clamp(s0 + i * rate, 0.0, last);
        size_t k = static_cast<size_t>(pos);
        float a = static_cast<float>(pos - static_cast<double>(k));
        float s = m_pack[k] * (1.0f - a) + m_pack[k + 1] * a;
        size_t at = static_cast<size_t>((v.t + i) & (kRing - 1));
        v.acc[at] += w * g * s;
        v.wsum[at] += w;
    }
    v.nextStart = v.t + static_cast<int64_t>(std::llround(pOut));
    v.prev = j;
    v.prevOffset = off;
    v.recent[v.recentAt++ % v.recent.size()] = j;
}

float EngineSound::voiceSample(GrainVoice& v, float rpm, bool wanted) {
    if (!wanted) {
        if (v.active) { v.active = false; std::fill(v.acc.begin(), v.acc.end(), 0.0f); std::fill(v.wsum.begin(), v.wsum.end(), 0.0f); }
        return 0.0f;
    }
    if (!v.active) { v.active = true; v.prev = -1; v.t = 0; v.nextStart = 0; }
    if (v.t >= v.nextStart) spawn(v, rpm);
    size_t at = static_cast<size_t>(v.t & (kRing - 1));
    // normalised overlap-add: the Hann windows sum to 1 at a constant rpm; when the rpm
    // (and so the hop) changes, dividing by the window sum keeps the level steady
    float y = v.acc[at] / std::max(v.wsum[at], 0.35f);
    v.acc[at] = 0.0f; v.wsum[at] = 0.0f;
    ++v.t;
    return y;
}

void EngineSound::render(float* out, int frames, const EngineControl& c) {
    if (!loaded()) return;
    std::uniform_real_distribution<float> uni(-1.0f, 1.0f), u01(0.0f, 1.0f);
    const float dt = 1.0f / kRate;

    // gear changes (once per block): an upshift under load cuts the ignition ~110 ms - the
    // AMG's "blat" - with an exhaust crack; a downshift brings a short burble
    if (c.gear != m_gear) {
        if (c.on && m_gear > 0 && c.gear > m_gear && c.throttle > 0.3f) {
            m_cut = 0.11f;
            m_pop = 0.9f; m_popThump = 1.0f; m_thumpPhase = 0.0f;
        } else if (c.on && c.gear > 0 && c.gear < m_gear && m_rpm > 2200.0f) {
            m_popTime = std::max(m_popTime, 0.18f);
        }
        m_gear = c.gear;
    }
    // engine start: the recorded crank, catch and flare; the granular idle fades in under it
    if (c.on && !m_wasOn && hasStart()) m_startT = 0.0f;
    if (!c.on) m_startT = -1.0f;
    m_wasOn = c.on;
    const float aRoad = onePole(380.0f), aRoad2 = onePole(170.0f), aGrass = onePole(120.0f), aGrassHp = onePole(2500.0f);
    const float aWind = onePole(1600.0f), aWind2 = onePole(400.0f), aHp = onePole(900.0f), aOff = onePole(1800.0f);
    const float aCab = onePole(650.0f), aCabB = onePole(90.0f), aInt = onePole(2400.0f);

    for (int s = 0; s < frames; ++s) {
        // --- control smoothing (the game updates at 60 Hz)
        m_gain += ((c.on ? 1.0f : 0.0f) - m_gain) * (c.on ? 0.0006f : 0.00025f);
        m_rpm += (std::clamp(c.rpm, 600.0f, 7200.0f) - m_rpm) * 0.0018f;                // ~13 ms
        if (m_cut > 0.0f) m_cut -= dt;
        float thrTarget = m_cut > 0.0f ? 0.0f : std::clamp(c.throttle, 0.0f, 1.0f);
        float rateUp = m_cut > 0.0f ? 0.004f : 0.0006f;
        m_thr += (thrTarget - m_thr) * (thrTarget > m_thr ? 0.0006f : (m_cut > 0.0f ? rateUp : 0.00018f));
        m_speed += (std::abs(c.speed) - m_speed) * 0.0004f;
        m_cockpit += ((c.cockpit ? 1.0f : 0.0f) - m_cockpit) * 0.00012f;                // ~200 ms
        m_slip += (c.slip - m_slip) * 0.0015f;
        m_paved += (c.paved - m_paved) * 0.0008f;
        m_ground += (c.grounded - m_ground) * 0.002f;
        if (m_gain < 1e-4f && !c.on) {
            for (GrainVoice* v : {&m_vOn, &m_vOff, &m_vInt}) voiceSample(*v, m_rpm, false);
            continue;
        }

        // --- overrun crackle: a lift-off from a real throttle above ~3,000 rpm
        m_peakThr = std::max(m_peakThr * (1.0f - 0.6f * dt), m_thr);
        if (m_peakThr > 0.55f && thrTarget < 0.05f && m_cut <= 0.0f && m_rpm > 3000.0f && m_popTime <= 0.0f) {
            m_popTime = 0.35f + 0.45f * u01(m_rng) * std::min(1.0f, (m_rpm - 3000.0f) / 2500.0f);
            m_peakThr = 0.0f;
        }
        if (thrTarget > 0.1f) m_popTime = 0.0f;

        // --- engine start: the clip, the hand-over gain of the granular engine, the flare
        float startClip = 0.0f, engIn = 1.0f, flareRpm = 0.0f;
        if (m_startT >= 0.0f) {
            if (thrTarget > 0.1f && m_startT < m_startHand) m_startT = m_startHand;   // throttle: hand over at once
            size_t at = static_cast<size_t>(m_startT * kRate);
            if (at < m_start.size()) startClip = m_start[at] * m_startScale;
            float u = std::clamp((m_startT - m_startHand) / m_startFade, 0.0f, 1.0f);
            engIn = std::sin(0.5f * kPi * u);                                           // equal power with the clip's cos fade
            if (m_startT > m_startCatch) flareRpm = 900.0f + 800.0f * std::exp(-(m_startT - m_startCatch) / 0.8f);
            m_startT += dt;
            if (m_startT > 5.0f) m_startT = -1.0f;
        }

        // --- the granular engine
        const float R = std::max(m_rpm, flareRpm), L = m_thr;
        const float covOn = smoothstep(m_on.lo - 700.0f, m_on.lo + 150.0f, R);     // real on-load cycles available
        const float covOffHi = smoothstep(m_off.hi - 150.0f, m_off.hi + 600.0f, R); // above the recorded overrun
        const float covInt = smoothstep(m_int.lo - 700.0f, m_int.lo + 100.0f, R) * (1.0f - smoothstep(m_int.hi + 700.0f, m_int.hi + 1600.0f, R));
        const float wOn = std::sqrt(L), wOff = std::sqrt(1.0f - L);
        const bool needOn = (wOn > 0.01f && covOn > 0.001f) || (wOff > 0.01f && covOffHi > 0.001f);
        const bool needInt = m_cockpit > 0.001f && wOn > 0.01f && covInt > 0.001f;
        float sOff = voiceSample(m_vOff, R, true);
        float sOn = voiceSample(m_vOn, R, needOn);
        float sInt = voiceSample(m_vInt, R, needInt);
        // below the on-load recordings: the off-load cycle brightened (+~6 dB above 900 Hz:
        // combustion under load); above the overrun recordings: the on-load cycle dulled
        m_hpLoad += aHp * (sOff - m_hpLoad);
        float offLoaded = sOff + 0.7f * (sOff - m_hpLoad);
        m_lpOff += aOff * (sOn - m_lpOff);
        float onExt = covOn * sOn + (1.0f - covOn) * offLoaded;
        float offExt = (1.0f - covOffHi) * sOff + covOffHi * m_lpOff * 0.8f;
        // loudness: rises with rpm, and with load by ~9 dB from a closed to a wide-open throttle
        float level = (0.55f + 0.45f * smoothstep(800.0f, 6200.0f, R)) * (0.6f + 0.8f * L);
        float idleLevel = 0.55f * 0.6f * 0.6f;                                     // level x off weight at idle, closed throttle
        float ext = (onExt * wOn * 1.0f + offExt * wOff * 0.6f) * level * engIn + startClip * idleLevel;

        // interior: the exterior heard through the body (low-pass ~650 Hz + low boost), with
        // the recorded in-cabin pulls on load
        m_cab1 += aCab * (ext - m_cab1);
        m_cab2 += aCab * (m_cab1 - m_cab2);
        m_cabB += aCabB * (ext - m_cabB);
        m_intLp += aInt * (sInt - m_intLp);
        float cabin = m_cab2 * 1.2f + m_cabB * 0.6f;
        float intOn = covInt * wOn * 0.85f;
        float interior = cabin * (1.0f - intOn) + m_intLp * level * intOn;
        // engine bus (refinement pass): -6 dB against the first version, a 9 kHz low-pass
        // (MP3 hash and combustion fizz above it only tire the ear), then a gentle RMS
        // compressor: 2:1 above -26 dBFS with a 6 dB soft knee, 10 ms attack, 250 ms release
        float eng = (ext * (1.0f - m_cockpit) + interior * 0.85f * m_cockpit) * 0.105f;
        {   // RBJ low-pass biquad, 9 kHz, Q 0.707 (transposed direct form II)
            static const float b0 = 0.2132f, b1 = 0.4264f, b2 = 0.2132f, a1 = -0.3393f, a2 = 0.1918f;
            float y0 = b0 * eng + m_lpZ1;
            m_lpZ1 = b1 * eng - a1 * y0 + m_lpZ2;
            m_lpZ2 = b2 * eng - a2 * y0;
            eng = y0;
        }

        // exhaust cracks (overrun burble, shift blat): short noise bursts with a body thump
        if (m_popTime > 0.0f) {
            m_popTime -= dt;
            if (u01(m_rng) < dt / 0.07f) { m_pop = 0.35f + 0.55f * u01(m_rng); m_popThump = m_pop; m_thumpPhase = 0.0f; }
        }
        m_pop *= 0.9968f;
        m_popThump *= 0.9986f;
        m_popLp += 0.14f * (uni(m_rng) * m_pop - m_popLp);
        m_thumpPhase += 75.0f * dt;
        eng += (m_popLp * 0.8f + std::sin(2.0f * kPi * m_thumpPhase) * m_popThump * 0.45f) * 0.03f * (1.0f - 0.5f * m_cockpit);
        {
            float e2 = eng * eng;
            m_compEnv += (e2 - m_compEnv) * (e2 > m_compEnv ? 0.0023f : 0.00009f);
            float lev = 10.0f * std::log10(m_compEnv + 1e-12f), over = lev + 26.0f;       // dB over the threshold
            float red = over <= -3.0f ? 0.0f : over >= 3.0f ? 0.5f * over : 0.5f * (over + 3.0f) * (over + 3.0f) / 12.0f;
            eng *= std::pow(10.0f, -red / 20.0f);
        }

        // --- tyres and road (from the Jolt wheel telemetry)
        const float sp = m_speed, gr = m_ground;
        float n = uni(m_rng);
        m_road1 += aRoad * (n - m_road1);
        m_road2 += aRoad2 * (m_road1 - m_road2);
        float roll = std::pow(std::min(sp / 30.0f, 1.6f), 1.3f) * gr;
        // paving: coarse rolling roar; lawn: a deeper rumble plus the swish of the grass
        float road = m_road2 * roll * (1.2f * m_paved + 1.6f * (1.0f - m_paved));
        m_grass1 += aGrass * (n - m_grass1);
        m_grassHp += aGrassHp * (n - m_grassHp);
        m_grassEnv += 0.0008f * (std::abs(uni(m_rng)) - m_grassEnv);
        float grass = ((n - m_grassHp) * 0.025f * (0.4f + 1.6f * m_grassEnv) + m_grass1 * 0.25f) * std::min(sp / 8.0f, 1.5f) * (1.0f - m_paved) * gr;
        // squeal: two resonances of the tread (state-variable band-passes) on wandering
        // pitch, once the combined slip passes ~10 %
        float sq = smoothstep(0.10f, 0.35f, m_slip) * smoothstep(1.5f, 5.0f, sp) * m_paved * gr;
        float squeal = 0.0f;
        if (sq > 1e-3f) {
            m_sqWob += 0.0005f * (uni(m_rng) - m_sqWob);
            const float fc[2] = {1180.0f * (1.0f + 0.06f * m_sqWob + 0.08f * (m_slip - 0.2f)), 2150.0f * (1.0f + 0.05f * m_sqWob)};
            for (int k = 0; k < 2; ++k) {
                float f = 2.0f * std::sin(kPi * fc[k] / kRate);
                float high = n - m_sq[k][0] - 0.07f * m_sq[k][1];
                m_sq[k][1] += f * high;
                m_sq[k][0] += f * m_sq[k][1];
                squeal += m_sq[k][1] * (k == 0 ? 0.6f : 0.35f);
            }
            squeal *= 0.045f * sq;
        } else {
            m_sq[0][0] = m_sq[0][1] = m_sq[1][0] = m_sq[1][1] = 0.0f;
        }
        m_wind1 += aWind * (n - m_wind1);
        m_wind2 += aWind2 * (m_wind1 - m_wind2);
        float wind = (m_wind1 - m_wind2) * 0.05f * (sp / 40.0f) * (sp / 40.0f);
        float tyres = (road * 0.45f + grass) * (1.0f + 0.3f * m_cockpit) + (squeal + wind) * (1.0f - 0.45f * m_cockpit);

        // soft limiter on the whole vehicle bus: linear to -10 dBFS, then a tanh knee that
        // never exceeds -4.4 dBFS (no hard clipping in the mixer)
        float y = (eng + tyres * 0.4f) * m_gain;
        float ay = std::abs(y);
        if (ay > 0.316f) y = std::copysign(0.316f + 0.284f * std::tanh((ay - 0.316f) / 0.284f), y);
        out[2 * s] += y;
        out[2 * s + 1] += y * 0.97f + (squeal + grass) * 0.008f * m_gain;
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
    double sq = 0.0;
    size_t hot = 0;
    for (float v : buf) { peak = std::max(peak, std::abs(v)); sq += double(v) * v; hot += std::abs(v) > 0.9f; }
    // the live mixer plays these values as they are (x 30000 into 16 bit): report its level
    LOG_INFO("engine soundtrack (live level): peak %.1f dBFS, rms %.1f dBFS, %.3f %% of samples above -1 dBFS",
             20.0 * std::log10(peak), 10.0 * std::log10(sq / buf.size() + 1e-20), 100.0 * hot / buf.size());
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
