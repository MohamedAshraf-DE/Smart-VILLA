// Smart Villa - Phase 2 graphics foundation (OpenGL 4.5 core + FreeGLUT).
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
        else if (a == "--help" || a == "-h") {
            std::printf("SmartVilla [--width W --height H] [--fullscreen] [--novsync] [--gldebug]\n"
                        "           [--capture] [--benchmark SECONDS --label NAME]\n");
            return 0;
        }
    }
    if (!sv::paths::init()) {
        std::fprintf(stderr, "Could not find the project folder (assets/ and shaders/) above the executable.\n");
        return 1;
    }
    sv::logInit(sv::paths::output("logs") + "smartvilla.log");
    LOG_INFO("Smart Villa Phase 2 | root %s", sv::paths::root().c_str());

    sv::Application app(opt);
    int code = app.run(argc, argv);
    sv::logShutdown();
    return code;
}
