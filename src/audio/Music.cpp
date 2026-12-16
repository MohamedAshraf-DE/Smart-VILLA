// Phase 7: local music playback (see Music.h).
#include "audio/Music.h"

#include "core/Log.h"

#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <mutex>
#include <thread>
#include <vector>

#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfreadwrite.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "ole32.lib")

namespace sv::audio::music {

namespace {
constexpr int kRate = 44100;
constexpr float kPi = 3.14159265f;
constexpr size_t kRingFrames = kRate * 2;   // 2 s decoded ahead
const DWORD kAudioStream = static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM);
const DWORD kAllStreams = static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS);

struct Track { std::wstring path; std::string title; double start = 0.0; };

struct Deck {
    // requests from the control side (under lock)
    int wantTrack = -1;          // load this track and seek to its start
    int generation = 0;
    // decoded audio (under lock)
    std::vector<float> ring = std::vector<float>(kRingFrames * 2);
    size_t rd = 0, wr = 0, count = 0;
    bool eof = false, ended = false;
    int track = -1;              // track whose audio is in the ring
    double basePos = 0.0;        // seconds at the first frame decoded after the seek
    uint64_t consumed = 0;       // frames the mixer took since then
    // playback (mixer)
    float level = 0.0f, target = 0.0f;   // fade 0..1 (equal-power curve applied in the mix)
    float fadeRate = 1.0f / (0.25f * kRate);
    // decoder thread only
    IMFSourceReader* reader = nullptr;
    int readerTrack = -1, srcRate = kRate, srcCh = 2, gen = -1;
    uint64_t skipFrames = 0;     // source frames still to drop before the start time
    std::chrono::steady_clock::time_point seekClock;
    std::vector<float> spill;    // decoded frames that did not fit in the ring yet
    bool srcDone = false;        // the reader reached the end (eof once the spill is drained)
    double rsPhase = 0.0;        // linear resampler
    float rsPrev[2] = {0, 0};
};

struct State {
    std::vector<Track> tracks;
    std::mutex lock;
    std::thread thread;
    std::atomic<bool> running{false};
    Deck decks[4];               // 0, 1 = car (cross-fade pair), 2 = radio, 3 = narration
    Track narr;                  // Phase 9.1: empty path = not available
    bool narrCued = false;
    int carCur = 0, carPending = -1;   // pending: deck loading the next track
    int carSel = -1;                   // selected track
    bool carPaused = true;
    bool radio = false;
    float radioGain = 0.0f, radioPan = 0.0f, radioMuffle = 0.0f;
    float carPresent = 0.0f, carCabin = 0.0f;
    // mixer filter state
    float rG = 0, rP = 0, rM = 0, cP = 0, cC = 0;   // smoothed parameters
    float rHp = 0, rLp = 0, rMf = 0, cLp[2] = {0, 0}, lastSample[2] = {0, 0};
};
State* s = nullptr;

constexpr int kNarration = 1 << 20;   // track id of the narration (not part of the numbered tracks)
constexpr float kNarrationGain = 1.35f;   // the recording peaks at 0.45
const Track& trackOf(int id) { return id == kNarration ? s->narr : s->tracks[static_cast<size_t>(id)]; }

std::string prettyTitle(std::wstring stem) {
    std::string t;
    for (wchar_t c : stem) t += c < 128 ? static_cast<char>(c) : '?';   // file names here are ASCII
    for (const char* junk : {"_(mp3.pm)", "(mp3.pm)"}) {
        size_t p = t.find(junk);
        if (p != std::string::npos) t.erase(p);
    }
    std::replace(t.begin(), t.end(), '_', ' ');
    // "Artist - Song - Artist - Song" -> "Artist - Song"
    std::vector<std::string> parts;
    for (size_t p = 0;;) {
        size_t q = t.find(" - ", p);
        parts.push_back(t.substr(p, q == std::string::npos ? std::string::npos : q - p));
        if (q == std::string::npos) break;
        p = q + 3;
    }
    if (parts.size() % 2 == 0 && std::equal(parts.begin(), parts.begin() + parts.size() / 2, parts.begin() + parts.size() / 2)) {
        parts.resize(parts.size() / 2);
        t.clear();
        for (size_t i = 0; i < parts.size(); ++i) t += (i ? " - " : "") + parts[i];
    }
    if (t.size() <= 4) for (char& c : t) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return t;
}

std::string lower(std::string x) {
    for (char& c : x) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return x;
}

// ---- decoder thread ---------------------------------------------------------------------
void closeReader(Deck& d) {
    if (d.reader) d.reader->Release();
    d.reader = nullptr;
    d.readerTrack = -1;
}

bool openReader(Deck& d, int track) {
    closeReader(d);
    IMFSourceReader* r = nullptr;
    if (FAILED(MFCreateSourceReaderFromURL(trackOf(track).path.c_str(), nullptr, &r))) {
        LOG_WARN("music: cannot open %s", trackOf(track).title.c_str());
        return false;
    }
    r->SetStreamSelection(kAllStreams, FALSE);
    r->SetStreamSelection(kAudioStream, TRUE);
    IMFMediaType* want = nullptr;
    MFCreateMediaType(&want);
    want->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
    want->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_Float);
    HRESULT hr = r->SetCurrentMediaType(kAudioStream, nullptr, want);
    want->Release();
    IMFMediaType* got = nullptr;
    if (FAILED(hr) || FAILED(r->GetCurrentMediaType(kAudioStream, &got))) {
        LOG_WARN("music: no float PCM output for %s", trackOf(track).title.c_str());
        r->Release();
        return false;
    }
    UINT32 rate = kRate, ch = 2;
    got->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &rate);
    got->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &ch);
    got->Release();
    d.reader = r;
    d.readerTrack = track;
    d.srcRate = static_cast<int>(rate);
    d.srcCh = static_cast<int>(std::max(1u, ch));
    return true;
}

void seekReader(Deck& d, double sec) {
    PROPVARIANT pv;
    PropVariantInit(&pv);
    pv.vt = VT_I8;
    pv.hVal.QuadPart = 0;
    d.reader->SetCurrentPosition(GUID_NULL, pv);
    PropVariantClear(&pv);
    // Media Foundation's seek (and its sample times) in VBR MP3s without a seek table are
    // estimates, off by up to ~0.5 s here; so rewind to 0, where they are exact, and count
    // decoded frames up to the start time (MP3 decodes at a few hundred times real time)
    d.skipFrames = static_cast<uint64_t>(sec * d.srcRate + 0.5);
    d.seekClock = std::chrono::steady_clock::now();
    d.rsPhase = 0.0;
    d.rsPrev[0] = d.rsPrev[1] = 0.0f;
}

// one decoded block into the ring (resampled to 44.1 kHz stereo); false at the end
bool decodeBlock(Deck& d) {
    DWORD idx = 0, flags = 0;
    LONGLONG ts = 0;
    IMFSample* smp = nullptr;
    if (FAILED(d.reader->ReadSample(kAudioStream, 0, &idx, &flags, &ts, &smp)) ||
        (flags & MF_SOURCE_READERF_ENDOFSTREAM)) {
        if (smp) smp->Release();
        return false;
    }
    if (!smp) return true;
    IMFMediaBuffer* buf = nullptr;
    smp->ConvertToContiguousBuffer(&buf);
    BYTE* data = nullptr;
    DWORD bytes = 0;
    std::vector<float> out;
    if (buf && SUCCEEDED(buf->Lock(&data, nullptr, &bytes))) {
        const float* f = reinterpret_cast<const float*>(data);
        size_t frames = bytes / (sizeof(float) * d.srcCh);
        size_t first = static_cast<size_t>(std::min<uint64_t>(d.skipFrames, frames));   // sample-accurate start
        if (d.skipFrames > 0 && d.skipFrames <= frames)
            LOG_INFO("music: at the start time after %.0f ms of decoding",
                     std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - d.seekClock).count());
        d.skipFrames -= first;
        out.reserve((frames - first) * 2 * kRate / d.srcRate + 4);
        const double step = static_cast<double>(d.srcRate) / kRate;
        for (size_t i = first; i < frames; ++i) {
            float l = f[i * d.srcCh], r = d.srcCh > 1 ? f[i * d.srcCh + 1] : l;
            if (d.srcRate == kRate) { out.push_back(l); out.push_back(r); continue; }
            while (d.rsPhase < 1.0) {   // linear interpolation between the previous and this frame
                float a = static_cast<float>(d.rsPhase);
                out.push_back(d.rsPrev[0] + (l - d.rsPrev[0]) * a);
                out.push_back(d.rsPrev[1] + (r - d.rsPrev[1]) * a);
                d.rsPhase += step;
            }
            d.rsPhase -= 1.0;
            d.rsPrev[0] = l;
            d.rsPrev[1] = r;
        }
        buf->Unlock();
    }
    if (buf) buf->Release();
    smp->Release();
    d.spill.insert(d.spill.end(), out.begin(), out.end());
    return true;
}

// moves spilled frames into the ring; true when all of them fit
bool flush(Deck& d, int gen) {
    std::lock_guard<std::mutex> l(s->lock);
    if (d.generation != gen) { d.spill.clear(); return true; }   // a newer request: discard
    size_t n = std::min(d.spill.size() / 2, kRingFrames - d.count);
    for (size_t i = 0; i < n; ++i) {
        d.ring[d.wr * 2] = d.spill[i * 2];
        d.ring[d.wr * 2 + 1] = d.spill[i * 2 + 1];
        d.wr = (d.wr + 1) % kRingFrames;
    }
    d.count += n;
    d.spill.erase(d.spill.begin(), d.spill.begin() + static_cast<std::ptrdiff_t>(n * 2));
    return d.spill.empty();
}

void decoderMain() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    MFStartup(MF_VERSION, MFSTARTUP_LITE);
    while (s->running) {
        bool busy = false;
        for (Deck& d : s->decks) {
            int want = -1, gen = 0;
            size_t free = 0;
            bool eof = false;
            {
                std::lock_guard<std::mutex> l(s->lock);
                if (d.wantTrack >= 0 && d.gen != d.generation) {   // new request: reset the ring
                    want = d.wantTrack;
                    d.rd = d.wr = d.count = 0;
                    d.eof = d.ended = false;
                    d.track = want;
                    d.basePos = trackOf(want).start;
                    d.consumed = 0;
                }
                gen = d.generation;
                free = kRingFrames - d.count;
                eof = d.eof;
            }
            if (want >= 0) {
                if (d.readerTrack != want && !openReader(d, want)) {
                    std::lock_guard<std::mutex> l(s->lock);
                    d.eof = true;
                    d.gen = gen;
                    continue;
                }
                d.spill.clear();
                d.srcDone = false;
                seekReader(d, trackOf(want).start);
                d.gen = gen;
            }
            if (!d.reader || d.gen != gen || eof) continue;
            bool drained = flush(d, gen);
            if (d.srcDone) {
                if (drained) { std::lock_guard<std::mutex> l(s->lock); if (d.generation == gen) d.eof = true; }
                continue;
            }
            if (!drained || free < kRate / 4) continue;
            busy = true;
            for (int k = 0; (k < 4 || d.skipFrames > 0) && d.spill.size() < kRate; ++k)
                if (!decodeBlock(d)) { d.srcDone = true; break; }
            flush(d, gen);
        }
        if (!busy) Sleep(8);
    }
    for (Deck& d : s->decks) closeReader(d);
    MFShutdown();
    CoUninitialize();
}

void request(Deck& d, int track) {   // under lock
    d.wantTrack = track;
    ++d.generation;
    d.count = d.rd = d.wr = 0;
    d.eof = d.ended = false;
    d.track = track;
    d.basePos = trackOf(track).start;
    d.consumed = 0;
}

// copies up to frames from the ring, advancing the position; zero-pads an underrun
void take(Deck& d, float* dst, int frames) {
    int n = static_cast<int>(std::min<size_t>(frames, d.count));
    for (int i = 0; i < n; ++i) {
        dst[2 * i] = d.ring[d.rd * 2];
        dst[2 * i + 1] = d.ring[d.rd * 2 + 1];
        d.rd = (d.rd + 1) % kRingFrames;
    }
    for (int i = n; i < frames; ++i) dst[2 * i] = dst[2 * i + 1] = 0.0f;
    d.count -= n;
    d.consumed += n;
    if (d.eof && d.count == 0 && n < frames) d.ended = true;
}
} // namespace

bool init(const std::string& folder, const std::wstring& narration, double narrationStart) {
    if (s) return true;
    namespace fs = std::filesystem;
    std::error_code ec;
    std::vector<Track> found;
    if (!fs::is_directory(folder, ec)) LOG_INFO("music: no folder %s", folder.c_str());
    else for (const auto& e : fs::directory_iterator(folder, ec)) {
        if (!narration.empty() && fs::equivalent(e.path(), narration, ec)) continue;   // never a radio song
        std::string ext = lower(e.path().extension().string());
        if (ext != ".mp3" && ext != ".m4a" && ext != ".wma" && ext != ".wav" && ext != ".aac") continue;
        Track t;
        t.path = e.path().wstring();
        t.title = prettyTitle(e.path().stem().wstring());
        std::string key = lower(e.path().stem().string());
        // the requested start times (seeked at play time; the files are never modified)
        if (key.find("denver") != std::string::npos) t.start = 102.0;
        else if (key.find("abd") != std::string::npos) t.start = 87.0;
        found.push_back(t);
    }
    if (found.empty()) LOG_INFO("music: %s holds no tracks", folder.c_str());
    if (found.empty() && narration.empty()) return false;
    // keys 1-4: John Denver, ABD, then the others by name
    auto rank = [](const Track& t) {
        std::string k = lower(t.title);
        return k.find("denver") != std::string::npos ? 0 : k.find("abd") != std::string::npos ? 1 : 2;
    };
    std::sort(found.begin(), found.end(), [&](const Track& a, const Track& b) {
        return rank(a) != rank(b) ? rank(a) < rank(b) : lower(a.title) < lower(b.title);
    });
    s = new State();
    s->tracks = std::move(found);
    s->narr = {narration, "narration", narrationStart};
    for (size_t i = 0; i < s->tracks.size(); ++i)
        LOG_INFO("music: track %zu \"%s\" starts at %.0f s", i + 1, s->tracks[i].title.c_str(), s->tracks[i].start);
    s->running = true;
    s->thread = std::thread(decoderMain);
    return true;
}

void shutdown() {
    if (!s) return;
    s->running = false;
    if (s->thread.joinable()) s->thread.join();
    delete s;
    s = nullptr;
}

int trackCount() { return s ? static_cast<int>(s->tracks.size()) : 0; }
std::string title(int t) { return s && t >= 0 && t < trackCount() ? s->tracks[t].title : std::string(); }

float mix(float* acc, int frames) {
    if (!s) return 0.0f;
    static std::vector<float> tmp, car;   // mixer thread only
    tmp.assign(static_cast<size_t>(frames) * 2, 0.0f);
    car.assign(static_cast<size_t>(frames) * 2, 0.0f);
    float carLevel = 0.0f;
    std::lock_guard<std::mutex> l(s->lock);
    // ---- the car: up to two decks cross-fading
    if (s->carPending >= 0) {   // the next track starts once 0.25 s of it is decoded
        Deck& n = s->decks[s->carPending];
        if (n.count > kRate / 4 || n.eof) {
            s->decks[s->carCur].target = 0.0f;
            s->decks[s->carCur].fadeRate = 1.0f / (1.4f * kRate);
            n.target = s->carPaused ? 0.0f : 1.0f;
            n.fadeRate = 1.0f / (1.4f * kRate);
            s->carCur = s->carPending;
            s->carPending = -1;
        }
    }
    for (int k = 0; k < 2; ++k) {
        Deck& d = s->decks[k];
        if (d.level <= 0.0f && d.target <= 0.0f) continue;   // paused / silent: position kept
        take(d, tmp.data(), frames);
        for (int i = 0; i < frames; ++i) {
            d.level += std::clamp(d.target - d.level, -d.fadeRate, d.fadeRate);
            float g = std::sin(0.5f * kPi * d.level);
            car[2 * i] += tmp[2 * i] * g;
            car[2 * i + 1] += tmp[2 * i + 1] * g;
        }
        if (k == s->carCur) carLevel = d.level;
    }
    // in the cabin: clear, full stereo; from the chase camera: through the body (low-passed,
    // narrower, quieter); out of the car: silent (the stereo is the car's)
    const float aP = 1.0f / (0.3f * kRate);
    for (int i = 0; i < frames; ++i) {
        s->cP += std::clamp(s->carPresent - s->cP, -aP, aP);
        s->cC += (s->carCabin - s->cC) * 0.0002f;
        float cutoff = 1100.0f + (18000.0f - 1100.0f) * s->cC * s->cC;
        float a = 1.0f - std::exp(-2.0f * kPi * cutoff / kRate);
        float gain = 0.63f * s->cP * (0.38f + 0.62f * s->cC);   // ~+5 dB over the first mix (0.36)
        float width = 0.35f + 0.65f * s->cC;
        float L = car[2 * i], R = car[2 * i + 1];
        float m = 0.5f * (L + R), sd = 0.5f * (L - R) * width;
        L = m + sd;
        R = m - sd;
        s->cLp[0] += a * (L - s->cLp[0]);
        s->cLp[1] += a * (R - s->cLp[1]);
        acc[2 * i] += s->cLp[0] * gain;
        acc[2 * i + 1] += s->cLp[1] * gain;
    }
    carLevel *= s->cP * (0.6f + 0.4f * s->cC);
    // ---- the bedroom radio: a small mono speaker in the room, placed by the listener
    Deck& r = s->decks[2];
    // the radio starts (fades in) only once its audio is decoded: the first sound is 1:42 exactly
    const bool radioReady = r.level > 0.0f || r.count >= static_cast<size_t>(frames) || r.eof;
    if ((r.level > 0.0f || r.target > 0.0f) && radioReady) {
        take(r, tmp.data(), frames);
        const float hp = 1.0f - std::exp(-2.0f * kPi * 140.0f / kRate), lp = 1.0f - std::exp(-2.0f * kPi * 6500.0f / kRate);
        for (int i = 0; i < frames; ++i) {
            r.level += std::clamp(r.target - r.level, -r.fadeRate, r.fadeRate);
            s->rG += (s->radioGain - s->rG) * 0.0005f;
            s->rP += (s->radioPan - s->rP) * 0.0005f;
            s->rM += (s->radioMuffle - s->rM) * 0.0005f;
            float x = 0.5f * (tmp[2 * i] + tmp[2 * i + 1]);
            s->rHp += hp * (x - s->rHp);
            x -= s->rHp;                                   // no deep bass from a small cabinet
            s->rLp += lp * (x - s->rLp);
            x = s->rLp;
            float mc = 6500.0f * std::pow(700.0f / 6500.0f, s->rM);   // walls and doors in between
            s->rMf += (1.0f - std::exp(-2.0f * kPi * mc / kRate)) * (x - s->rMf);
            float y = s->rMf * std::sin(0.5f * kPi * r.level) * s->rG * 1.03f;   // ~+5 dB over the first mix (0.6)
            float pa = (s->rP + 1.0f) * 0.25f * kPi;
            acc[2 * i] += y * std::cos(pa) * 1.414f;
            acc[2 * i + 1] += y * std::sin(pa) * 1.414f;
        }
    }
    // ---- Phase 9.1: the narration. Its first frame is the recording's start point exactly
    Deck& v = s->decks[3];
    if ((v.level > 0.0f || v.target > 0.0f) && (v.consumed > 0 || v.count >= static_cast<size_t>(frames) || v.eof)) {
        take(v, tmp.data(), frames);
        for (int i = 0; i < frames; ++i) {
            v.level += std::clamp(v.target - v.level, -v.fadeRate, v.fadeRate);
            const float g = std::sin(0.5f * kPi * v.level) * kNarrationGain;
            acc[2 * i] += tmp[2 * i] * g;
            acc[2 * i + 1] += tmp[2 * i + 1] * g;
        }
        if (v.target <= 0.0f && v.level <= 0.0f) s->narrCued = false;
    }
    return carLevel;
}

bool narrationAvailable() { return s && !s->narr.path.empty(); }
void narrationCue() {
    if (!narrationAvailable()) return;
    std::lock_guard<std::mutex> l(s->lock);
    Deck& v = s->decks[3];
    if (s->narrCued && v.consumed == 0 && !v.ended) return;   // already waiting at the start point
    request(v, kNarration);
    v.level = v.target = 0.0f;
    s->narrCued = true;
}
void narrationPlay() {
    if (!narrationAvailable()) return;
    narrationCue();
    std::lock_guard<std::mutex> l(s->lock);
    s->decks[3].target = 1.0f;
    s->decks[3].fadeRate = 1.0f / (0.35f * kRate);   // the recording is already running there: no click (first word 1.2 s in)
}
void narrationStop(float fade) {
    if (!narrationAvailable()) return;
    std::lock_guard<std::mutex> l(s->lock);
    s->decks[3].target = 0.0f;
    s->decks[3].fadeRate = 1.0f / (std::max(fade, 0.02f) * kRate);
}
bool narrationPlaying() { return s && s->decks[3].target > 0.0f && !s->decks[3].ended; }
double narrationTime() {
    if (!s) return 0.0;
    std::lock_guard<std::mutex> l(s->lock);
    return static_cast<double>(s->decks[3].consumed) / kRate;
}
float narrationLevel() { return s ? s->decks[3].level : 0.0f; }

void waitDecoded(int frames) {
    if (!s) return;
    for (int tries = 0; tries < 1500; ++tries) {
        bool ready = true;
        {
            std::lock_guard<std::mutex> l(s->lock);
            for (const Deck& d : s->decks)
                if ((d.target > 0.0f || d.level > 0.0f) && d.track >= 0 && d.count < static_cast<size_t>(frames) && !d.eof) ready = false;
        }
        if (ready) return;
        Sleep(2);
    }
}

void radioSet(bool on) {
    if (!s) return;
    std::lock_guard<std::mutex> l(s->lock);
    s->radio = on;
    Deck& r = s->decks[2];
    if (s->tracks.empty()) return;
    if (on && r.track < 0) request(r, 0);   // track 0: John Denver (from 1:42)
    r.target = on ? 1.0f : 0.0f;
    r.fadeRate = 1.0f / ((on ? 0.6f : 0.35f) * kRate);
}
bool radioOn() { return s && s->radio; }
void radioPlace(float gain, float pan, float muffle) {
    if (!s) return;
    s->radioGain = gain;
    s->radioPan = pan;
    s->radioMuffle = muffle;
}

void carSelect(int track) {
    if (!s || track < 0 || track >= trackCount()) return;
    std::lock_guard<std::mutex> l(s->lock);
    int next = s->carPending >= 0 ? s->carPending : 1 - s->carCur;
    Deck& cur = s->decks[s->carCur];
    if (cur.level <= 0.0f && cur.target <= 0.0f && s->carPending < 0) next = s->carCur;   // nothing playing: load in place
    request(s->decks[next], track);
    s->decks[next].level = 0.0f;
    s->decks[next].target = 0.0f;
    s->carPending = next;
    s->carSel = track;
    s->carPaused = false;
}
void carPause(bool paused, float fade) {
    if (!s) return;
    std::lock_guard<std::mutex> l(s->lock);
    if (s->carSel < 0) return;
    s->carPaused = paused;
    Deck& d = s->decks[s->carCur];
    d.target = paused ? 0.0f : 1.0f;
    d.fadeRate = 1.0f / ((fade > 0.0f ? fade : paused ? 0.4f : 0.6f) * kRate);
}
void carToggle() {
    if (!s) return;
    if (s->carSel < 0) { carSelect(0); return; }
    carPause(!s->carPaused);
}
bool carPlaying() { return s && s->carSel >= 0 && !s->carPaused; }
int carTrack() { return s ? s->carSel : -1; }
double carPosition() {
    if (!s || s->carSel < 0) return 0.0;
    std::lock_guard<std::mutex> l(s->lock);
    const Deck& d = s->decks[s->carPending >= 0 ? s->carCur : s->carCur];
    return d.basePos + static_cast<double>(d.consumed) / kRate;
}
void carListener(float present, float cabin) {
    if (!s) return;
    s->carPresent = std::clamp(present, 0.0f, 1.0f);
    s->carCabin = std::clamp(cabin, 0.0f, 1.0f);
}

void update() {
    if (!s) return;
    int next = -1;
    {
        std::lock_guard<std::mutex> l(s->lock);
        Deck& r = s->decks[2];
        if (r.ended && s->radio) { request(r, r.track); r.level = 1.0f; }   // the radio plays it again from 1:42
        Deck& c = s->decks[s->carCur];
        if (c.ended && s->carPending < 0 && !s->carPaused && s->carSel >= 0) { c.ended = false; next = (s->carSel + 1) % trackCount(); }
    }
    if (next >= 0) carSelect(next);   // the car moves on to the next track
}

} // namespace sv::audio::music
