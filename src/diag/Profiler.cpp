#include "diag/Profiler.h"

#include <algorithm>
#include <numeric>
#include <windows.h>
#include <psapi.h>

namespace sv {

GpuProfiler::~GpuProfiler() {
    for (Frame& f : m_frames)
        if (f.queries[0]) glDeleteQueries(kMaxScopes, f.queries.data());
}

void GpuProfiler::init() {
    for (Frame& f : m_frames) glGenQueries(kMaxScopes, f.queries.data());
}

void GpuProfiler::beginFrame() {
    Frame& f = m_frames[m_index];
    // Read back the frame that used this slot kLatency frames ago (normally finished by now).
    if (f.pending) {
        GLint available = 0;
        glGetQueryObjectiv(f.queries[f.count - 1], GL_QUERY_RESULT_AVAILABLE, &available);
        if (available) {
            m_results.clear();
            m_total = 0.0;
            for (int i = 0; i < f.count; ++i) {
                GLuint64 ns = 0;
                glGetQueryObjectui64v(f.queries[i], GL_QUERY_RESULT, &ns);
                double ms = ns / 1.0e6;
                m_results.push_back({f.names[i], ms});
                m_total += ms;
            }
        }
    }
    f.count = 0;
    f.pending = false;
}

void GpuProfiler::begin(const char* name) {
    Frame& f = m_frames[m_index];
    if (m_open || f.count >= kMaxScopes) return;
    f.names[f.count] = name;
    glBeginQuery(GL_TIME_ELAPSED, f.queries[f.count]);
    m_open = true;
}

void GpuProfiler::end() {
    if (!m_open) return;
    glEndQuery(GL_TIME_ELAPSED);
    m_open = false;
    m_frames[m_index].count++;
}

void GpuProfiler::endFrame() {
    m_frames[m_index].pending = m_frames[m_index].count > 0;
    m_index = (m_index + 1) % kLatency;
}

void FrameStats::add(double s) { m_samples.push_back(s * 1000.0); }

double FrameStats::averageMs() const {
    if (m_samples.empty()) return 0.0;
    return std::accumulate(m_samples.begin(), m_samples.end(), 0.0) / m_samples.size();
}

double FrameStats::percentileMs(double p) const {
    if (m_samples.empty()) return 0.0;
    std::vector<double> s = m_samples;
    std::sort(s.begin(), s.end());
    size_t i = std::min(s.size() - 1, static_cast<size_t>(p * (s.size() - 1) + 0.5));
    return s[i];
}

double FrameStats::minMs() const { return m_samples.empty() ? 0.0 : *std::min_element(m_samples.begin(), m_samples.end()); }
double FrameStats::maxMs() const { return m_samples.empty() ? 0.0 : *std::max_element(m_samples.begin(), m_samples.end()); }

double FrameStats::onePercentLowFps() const {
    if (m_samples.empty()) return 0.0;
    std::vector<double> s = m_samples;
    std::sort(s.begin(), s.end(), std::greater<double>());
    size_t n = std::max<size_t>(1, s.size() / 100);
    double avg = std::accumulate(s.begin(), s.begin() + n, 0.0) / n;
    return 1000.0 / avg;
}

static unsigned long long fileTimeToU64(const FILETIME& f) {
    return (static_cast<unsigned long long>(f.dwHighDateTime) << 32) | f.dwLowDateTime;
}

SystemSnapshot SystemStats::sample() {
    SystemSnapshot s;
    PROCESS_MEMORY_COUNTERS_EX pmc{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof(pmc)))
        s.processRamMB = pmc.PrivateUsage / (1024.0 * 1024.0);

    FILETIME creation, exitT, kernel, user, now;
    GetProcessTimes(GetCurrentProcess(), &creation, &exitT, &kernel, &user);
    GetSystemTimeAsFileTime(&now);
    unsigned long long cpu = fileTimeToU64(kernel) + fileTimeToU64(user), wall = fileTimeToU64(now);
    if (m_lastWall && wall > m_lastWall) {
        SYSTEM_INFO si;
        GetSystemInfo(&si);
        s.processCpuPercent = 100.0 * static_cast<double>(cpu - m_lastCpu) / static_cast<double>(wall - m_lastWall) /
                              si.dwNumberOfProcessors;
    }
    m_lastCpu = cpu;
    m_lastWall = wall;

    // GL_NVX_gpu_memory_info (NVIDIA): values in KiB. The query synchronises with the
    // driver (measured: a ~8 ms frame spike every time it ran), so VRAM is re-read at
    // most every 10 s and the cached value is reported in between.
    const unsigned long long tenSeconds = 10ull * 10000000ull;   // FILETIME units: 100 ns
    if (m_lastVramWall && wall - m_lastVramWall < tenSeconds) {
        s.vramTotalMB = m_vramTotalMB;
        s.vramUsedMB = m_vramUsedMB;
    } else if (GLEW_NVX_gpu_memory_info) {
        m_lastVramWall = wall;
        GLint total = 0, available = 0;
        glGetIntegerv(GL_GPU_MEMORY_INFO_TOTAL_AVAILABLE_MEMORY_NVX, &total);
        glGetIntegerv(GL_GPU_MEMORY_INFO_CURRENT_AVAILABLE_VIDMEM_NVX, &available);
        s.vramTotalMB = total / 1024.0;
        s.vramUsedMB = (total - available) / 1024.0;
        m_vramTotalMB = s.vramTotalMB;
        m_vramUsedMB = s.vramUsedMB;
    }
    return s;
}

} // namespace sv
