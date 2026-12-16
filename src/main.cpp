// Smart Villa - Phase 4: photorealistic polish of the luxury villa (OpenGL 4.5 core + FreeGLUT).
// Entry point: parses the command line, prepares logging/paths and runs the Application.
#include "audio/EngineSound.h"
#include "audio/Music.h"
#include "core/Application.h"
#include "core/Log.h"
#include "core/Paths.h"

#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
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

namespace sv::villa { void exportHeights(const std::string& path, float x0, float z0, int nx, int nz, float step); }

int main(int argc, char** argv) {
    sv::AppOptions opt;
    std::string exportHeights;
    float exportGrid[5] = {-400, -800, 401, 401, 2};
#ifdef _DEBUG
    opt.glDebug = true;   // KHR_debug context in Debug builds
#endif
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&](const char* def) -> const char* { return i + 1 < argc ? argv[++i] : def; };
        if (a == "--width") opt.width = std::atoi(next("1600"));
        else if (a == "--height") opt.height = std::atoi(next("900"));
        else if (a == "--fullscreen") opt.fullscreen = true;
        else if (a == "--windowed") opt.windowed = true;
        else if (a == "--offscreen") opt.offscreen = true;
        else if (a == "--no-taa") opt.taa = false;
        else if (a == "--rain") opt.rain = true;
        else if (a == "--vsync") opt.vsync = true;
        else if (a == "--novsync") opt.vsync = false;
        else if (a == "--gldebug") opt.glDebug = true;
        else if (a == "--capture") opt.capture = true;
        else if (a == "--benchmark") opt.benchmarkSeconds = std::atof(next("30"));
        else if (a == "--label") opt.benchmarkLabel = next("default");
        else if (a == "--only") opt.captureOnly = next("");
        else if (a == "--view") opt.benchmarkView = std::atoi(next("-1"));
        else if (a == "--drive") opt.benchmarkDrive = true;
        else if (a == "--mountain") { opt.benchmarkDrive = true; opt.mountainDrive = true; }
        else if (a == "--cockpit") opt.benchmarkCockpit = true;
        else if (a == "--garage") opt.garageTest = true;
        else if (a == "--edgetest") opt.edgeTest = true;
        else if (a == "--launchtest") opt.edgeTest = opt.launchTest = true;
        else if (a == "--no-interp") opt.noInterp = true;
        else if (a == "--record") opt.recordDir = next("");
        else if (a == "--keytest") { opt.keytest = true; opt.capture = true; }
        else if (a == "--entrytest") { opt.entryTest = true; opt.capture = true; }
        else if (a == "--cockpittest") { opt.cockpitTest = true; opt.capture = true; }
        else if (a == "--drivetest") { opt.driveTest = true; opt.capture = true; }
        else if (a == "--resettest") { opt.resetTest = true; opt.capture = true; }
        else if (a == "--look") { opt.looks.push_back(next("")); opt.capture = true; }
        else if (a == "--cinematic") {   // Phase 9.1: [KM/H] = speed of the run-up (default: the sequence's own 38)
            opt.cinematic = true;
            if (i + 1 < argc && argv[i + 1][0] != '-') opt.cinematicKmh = static_cast<float>(std::atof(argv[++i]));
        }
        else if (a == "--music") {
            const std::string v = next("1");
            opt.cinematicSong = std::atoi(v.c_str());
            if (const size_t c = v.find(','); c != std::string::npos) opt.cinematicSongAt = static_cast<float>(std::atof(v.c_str() + c + 1));
        }
        else if (a == "--skip-at") opt.cinematicSkipAt = static_cast<float>(std::atof(next("10")));
        else if (a == "--record-every") opt.recordEvery = std::max(1, std::atoi(next("1")));
        else if (a == "--phase") opt.phase = next("day");
        else if (a == "--engine-sweep") opt.engineSweep = next("engine_sweep.wav");
        else if (a == "--music-test") opt.musicTest = next("music_test.wav");
        else if (a == "--export-heights") {   // Phase 8: OUT X0 Z0 NX NZ STEP (base landscape for the Blender pipeline)
            exportHeights = next("heights.f32");
            for (float& v : exportGrid) v = static_cast<float>(std::atof(next("0")));
        }
        else if (a == "--help" || a == "-h") {
            std::printf("SmartVilla [--width W --height H] [--fullscreen] [--novsync] [--offscreen] [--no-taa] [--gldebug]\n"
                        "           [--capture [--only TEXT]] [--benchmark SECONDS --label NAME [--view N] [--drive [--cockpit]]] [--record DIR [--drive|--garage]] [--garage [--no-interp]] [--keytest] [--cockpittest] [--look SPEC] [--windowed] [--rain]\n"
                        "           [--cinematic [KM/H] [--phase day|sunset|bluehour|night] [--offscreen | --record DIR]]\n");
            return 0;
        }
    }
    if (!sv::paths::init()) {
        std::fprintf(stderr, "Could not find the project folder (assets/ and shaders/) above the executable.\n");
        return 1;
    }
    sv::logInit(sv::paths::output("logs") + "smartvilla.log");
    LOG_INFO("Smart Villa Phase 7 | root %s", sv::paths::root().c_str());
    if (!exportHeights.empty()) {   // --export-heights (Phase 8): no window, just the height function
        sv::villa::exportHeights(exportHeights, exportGrid[0], exportGrid[1], static_cast<int>(exportGrid[2]),
                                 static_cast<int>(exportGrid[3]), exportGrid[4]);
        return 0;
    }
    if (!opt.musicTest.empty()) {   // --music-test OUT.wav (Phase 7): the music decks through the mixer, no device
        namespace m = sv::audio::music;
        if (!m::init(sv::paths::root() + "Music")) return 1;
        std::vector<short> pcm;
        std::vector<float> blk(2048);
        m::carListener(1.0f, 1.0f);
        m::radioPlace(1.0f, 0.0f, 0.0f);
        int block = 0;
        auto at = [&](double sec) { return block == static_cast<int>(sec * 44100 / 1024); };
        long long firstCar = -1;
        for (; block < static_cast<int>(19.0 * 44100 / 1024); ++block) {
            if (at(0.0)) m::carSelect(0);
            if (at(5.0)) m::carSelect(1);
            if (at(9.0)) m::carPause(true);
            if (at(10.0)) m::carPause(false);
            if (at(12.0)) m::carSelect(3);
            if (at(15.0)) { m::carPause(true); m::radioSet(true); }
            std::fill(blk.begin(), blk.end(), 0.0f);
            float lvl = m::mix(blk.data(), 1024);
            if (lvl > 0.0f && firstCar < 0) firstCar = static_cast<long long>(block) * 1024;
            for (float v : blk) pcm.push_back(static_cast<short>(std::clamp(v * 3.0f, -1.0f, 1.0f) * 32000.0f));
            if (block % 43 == 0) LOG_INFO("music test %.1f s: car track %d %s at %.2f s, level %.2f", block * 1024 / 44100.0, m::carTrack(),
                                          m::carPlaying() ? "playing" : "paused", m::carPosition(), lvl);
            Sleep(4);
            m::update();
        }
        LOG_INFO("music test: first car audio at output frame %lld", firstCar);
        m::shutdown();
        FILE* f = std::fopen(opt.musicTest.c_str(), "wb");
        if (!f) return 1;
        auto u32 = [&](uint32_t v) { std::fwrite(&v, 4, 1, f); };
        auto u16 = [&](uint16_t v) { std::fwrite(&v, 2, 1, f); };
        std::fwrite("RIFF", 1, 4, f); u32(36 + static_cast<uint32_t>(pcm.size() * 2)); std::fwrite("WAVEfmt ", 1, 8, f);
        u32(16); u16(1); u16(2); u32(44100); u32(44100 * 4); u16(4); u16(16);
        std::fwrite("data", 1, 4, f); u32(static_cast<uint32_t>(pcm.size() * 2)); std::fwrite(pcm.data(), 2, pcm.size(), f);
        std::fclose(f);
        return 0;
    }
    if (!opt.engineSweep.empty()) {   // --engine-sweep OUT.wav: scripted rev sweep through the engine sound, no window
        // Phase 6 hotfix: a drive cycle like the Jolt car's (gear ratios / shift map of
        // PhysicsWorld): idle, launch and full-throttle upshifts, overrun, a light cruise in
        // the driver's seat, the lawn, a slide, a stop
        std::vector<sv::audio::EngineControl> track;
        auto seg = [&](float secs, float r0, float r1, float thr, float v0, float v1, int gear, bool cockpit = false,
                       float slip = 0.0f, float paved = 1.0f) {
            for (int f = 0, n = static_cast<int>(secs * 30); f < n; ++f) {
                float t = f / static_cast<float>(n);
                sv::audio::EngineControl c;
                c.on = true; c.rpm = r0 + (r1 - r0) * t; c.throttle = thr; c.speed = v0 + (v1 - v0) * t;
                c.gear = gear; c.cockpit = cockpit; c.slip = slip; c.paved = paved;
                track.push_back(c);
            }
        };
        seg(2.5f, 900, 900, 0.0f, 0, 0, 0);             // idle
        seg(0.5f, 900, 2600, 1.0f, 0, 0, 0);            // blip in neutral
        seg(1.0f, 2600, 950, 0.0f, 0, 0, 0);            // fall back
        seg(0.8f, 1200, 3000, 1.0f, 0, 3, 1, false, 0.25f);   // launch, a little wheelspin
        seg(1.4f, 3000, 6200, 1.0f, 3, 13, 1);          // 1st
        seg(0.15f, 6200, 4300, 1.0f, 13, 13.2f, 2);     // upshift
        seg(2.2f, 4300, 6200, 1.0f, 13.2f, 21, 2);      // 2nd
        seg(0.15f, 6200, 4600, 1.0f, 21, 21.2f, 3);     // upshift
        seg(2.8f, 4600, 6200, 1.0f, 21.2f, 29, 3);      // 3rd
        seg(2.5f, 6200, 3400, 0.0f, 29, 22, 3);         // lift off: overrun
        seg(3.0f, 1900, 2200, 0.3f, 22, 25, 5, true);   // light cruise, driver's seat
        seg(2.0f, 2200, 3400, 0.9f, 25, 30, 5, true);   // squeeze on, driver's seat
        seg(2.0f, 1500, 1300, 0.2f, 8, 7, 2, false, 0.0f, 0.0f);   // on the lawn
        seg(1.2f, 2400, 1500, 0.0f, 15, 6, 3, false, 0.45f);       // braking slide
        seg(1.5f, 1100, 900, 0.0f, 6, 0, 1);            // to a stop
        seg(1.5f, 900, 900, 0.0f, 0, 0, 0);
        seg(1.5f, 900, 900, 0.0f, 0, 0, 0);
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
