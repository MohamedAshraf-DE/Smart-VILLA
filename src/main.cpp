// Smart Villa - Phase 4: photorealistic polish of the luxury villa (OpenGL 4.5 core + FreeGLUT).
// Entry point: parses the command line, prepares logging/paths and runs the Application.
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
        else if (a == "--record") opt.recordDir = next("");
        else if (a == "--keytest") { opt.keytest = true; opt.capture = true; }
        else if (a == "--look") { opt.looks.push_back(next("")); opt.capture = true; }
        else if (a == "--quality") {
            std::string q = next("high");
            opt.quality = q == "low" ? 0 : q == "medium" ? 1 : q == "ultra" ? 3 : 2;
        }
        else if (a == "--help" || a == "-h") {
            std::printf("SmartVilla [--width W --height H] [--fullscreen] [--novsync] [--gldebug]\n"
                        "           [--capture [--only TEXT]] [--benchmark SECONDS --label NAME [--view N]] [--record DIR] [--keytest] [--look SPEC] [--quality low|medium|high|ultra]\n");
            return 0;
        }
    }
    if (!sv::paths::init()) {
        std::fprintf(stderr, "Could not find the project folder (assets/ and shaders/) above the executable.\n");
        return 1;
    }
    sv::logInit(sv::paths::output("logs") + "smartvilla.log");
    LOG_INFO("Smart Villa Phase 4 | root %s", sv::paths::root().c_str());

    sv::Application app(opt);
    int code = app.run(argc, argv);
    sv::logShutdown();
    return code;
}
