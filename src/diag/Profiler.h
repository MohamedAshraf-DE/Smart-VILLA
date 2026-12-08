#pragma once
// Performance diagnostics.
//   GpuProfiler : GL_TIME_ELAPSED timer queries around each render pass. Results are read
//                 a few frames later (ring of query sets) so the CPU never waits for the GPU.
//   FrameStats  : rolling CPU frame-time statistics (average, percentiles, 1% low FPS).
//   SystemStats : process RAM, process CPU utilisation, VRAM (GL_NVX_gpu_memory_info).
#include "render/GL.h"

#include <array>
#include <string>
#include <vector>

namespace sv {

class GpuProfiler {
public:
    static constexpr int kMaxScopes = 24;
    static constexpr int kLatency = 4;

    ~GpuProfiler();
    void init();
    void beginFrame();
    void begin(const char* name);
    void end();
    void endFrame();

    struct Result { std::string name; double ms; };
    const std::vector<Result>& results() const { return m_results; }   // latest completed frame
    double totalMs() const { return m_total; }

private:
    struct Frame {
        std::array<GLuint, kMaxScopes> queries{};
        std::array<const char*, kMaxScopes> names{};
        int count = 0;
        bool pending = false;
    };
    std::array<Frame, kLatency> m_frames;
    int m_index = 0;
    bool m_open = false;
    std::vector<Result> m_results;
    double m_total = 0.0;
};

class GpuScope {
public:
    GpuScope(GpuProfiler& p, const char* name) : m_p(p) { m_p.begin(name); }
    ~GpuScope() { m_p.end(); }
private:
    GpuProfiler& m_p;
};

class FrameStats {
public:
    void add(double frameSeconds);
    void reset() { m_samples.clear(); }
    size_t count() const { return m_samples.size(); }
    double averageMs() const;
    double percentileMs(double p) const;   // e.g. 0.99 -> 99th percentile frame time
    double minMs() const;
    double maxMs() const;
    double averageFps() const { double a = averageMs(); return a > 0 ? 1000.0 / a : 0.0; }
    double onePercentLowFps() const;      // average FPS of the slowest 1% of frames
    const std::vector<double>& samplesMs() const { return m_samples; }

private:
    std::vector<double> m_samples;   // ms
};

struct SystemSnapshot {
    double processRamMB = 0.0;       // private working set
    double processCpuPercent = 0.0;  // of all logical cores
    double vramUsedMB = -1.0;        // whole GPU (all processes), -1 if not available
    double vramTotalMB = -1.0;
};

class SystemStats {
public:
    SystemSnapshot sample();   // CPU % is averaged since the previous call
private:
    unsigned long long m_lastWall = 0, m_lastCpu = 0;
    unsigned long long m_lastVramWall = 0;
    double m_vramTotalMB = 0.0, m_vramUsedMB = 0.0;
};

} // namespace sv
