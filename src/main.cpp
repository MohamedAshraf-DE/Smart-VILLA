// Smart Villa - Phase 4: photorealistic polish of the luxury villa (OpenGL 4.5 core + FreeGLUT).
// Entry point: parses the command line, prepares logging/paths and runs the Application.
#include "audio/EngineSound.h"
#include "core/Application.h"
#include "core/Log.h"
#include "core/Paths.h"

#include <cstdlib>
#include <cstring>
#include <string>

// Laptops with switchable graphics (NVIDIA Optimus / AMD PowerXpress) run programs on the
// integrated GPU unless the executable exports these documented symbols. They request the
// discrete GPU without changing any driver setting.
extern "C" {
__declspec(dllexport) unsigned long NvOptimusEnablement = 0x00000001;
__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
}

int main(int argc, char** argv) {
    sv::AppOptions opt;
#ifdef _DEBUG
    opt.glDebug = true;   // KHR_debug context in Debug builds
#endif
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&](const char* def) -> const char* { return i + 1 < argc ? argv[++i] : def; };
        if (a == "--width") opt.width = std::atoi(next("1600"));
        else if (a == "--height") opt.height = std::atoi(next("900"));
        else if (a == "--fullscreen") opt.fullscreen = true;
        else if (a == "--vsync") opt.vsync = true;
        else if (a == "--novsync") opt.vsync = false;
        else if (a == "--gldebug") opt.glDebug = true;
        else if (a == "--capture") opt.capture = true;
        else if (a == "--benchmark") opt.benchmarkSeconds = std::atof(next("30"));
        else if (a == "--label") opt.benchmarkLabel = next("default");
        else if (a == "--only") opt.captureOnly = next("");
        else if (a == "--view") opt.benchmarkView = std::atoi(next("-1"));
        else if (a == "--drive") opt.benchmarkDrive = true;
        else if (a == "--garage") opt.garageTest = true;
        else if (a == "--no-interp") opt.noInterp = true;
        else if (a == "--record") opt.recordDir = next("");
        else if (a == "--keytest") { opt.keytest = true; opt.capture = true; }
        else if (a == "--look") { opt.looks.push_back(next("")); opt.capture = true; }
        else if (a == "--quality") {
            std::string q = next("high");
            opt.quality = q == "low" ? 0 : q == "medium" ? 1 : q == "ultra" ? 3 : 2;
        }
        else if (a == "--engine-sweep") opt.engineSweep = next("engine_sweep.wav");
        else if (a == "--help" || a == "-h") {
            std::printf("SmartVilla [--width W --height H] [--fullscreen] [--novsync] [--gldebug]\n"
                        "           [--capture [--only TEXT]] [--benchmark SECONDS --label NAME [--view N]] [--record DIR [--drive|--garage]] [--garage [--no-interp]] [--keytest] [--look SPEC] [--quality low|medium|high|ultra]\n");
            return 0;
        }
    }
    if (!sv::paths::init()) {
        std::fprintf(stderr, "Could not find the project folder (assets/ and shaders/) above the executable.\n");
        return 1;
    }
    sv::logInit(sv::paths::output("logs") + "smartvilla.log");
    LOG_INFO("Smart Villa Phase 6 | root %s", sv::paths::root().c_str());
    if (!opt.engineSweep.empty()) {   // --engine-sweep OUT.wav: scripted rev sweep through the engine sound, no window
        std::vector<sv::audio::EngineControl> track;
        auto seg = [&](float secs, float r0, float r1, float thr, float v0, float v1) {
            for (int f = 0, n = static_cast<int>(secs * 30); f < n; ++f) {
                float t = f / static_cast<float>(n);
                track.push_back({true, r0 + (r1 - r0) * t, thr, v0 + (v1 - v0) * t});
            }
        };
        seg(2.0f, 890, 890, 0.0f, 0, 0);          // idle
        seg(0.6f, 890, 3200, 1.0f, 0, 0);         // blip
        seg(0.8f, 3200, 1000, 0.0f, 0, 0);        // fall back (pops)
        seg(4.0f, 2800, 6300, 1.0f, 3, 25);       // full-throttle pull through a gear
        seg(2.5f, 6300, 2000, 0.0f, 25, 18);      // lift off, overrun
        seg(3.0f, 2000, 2200, 0.3f, 18, 20);      // light-load cruise
        seg(2.0f, 1100, 900, 0.0f, 5, 0);         // to a stop
        track.push_back({false, 900, 0, 0});
        seg(1.5f, 900, 900, 0.0f, 0, 0);
        for (int f = static_cast<int>(track.size()) - 45; f < static_cast<int>(track.size()); ++f) track[f].on = false;   // shut off
        bool ok = sv::audio::renderEngineTrack(track, 30.0f, sv::paths::asset("audio"), opt.engineSweep);
        sv::logShutdown();
        return ok ? 0 : 1;
    }

    sv::Application app(opt);
    int code = app.run(argc, argv);
    sv::logShutdown();
    return code;
}
