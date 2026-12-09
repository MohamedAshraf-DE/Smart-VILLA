#pragma once
// Application: owns the window (FreeGLUT), the main loop, input, the scene and the
// renderer. FreeGLUT invokes static callbacks that forward to the single instance.
//
// Modes (command line):
//   (default)              interactive
//   --capture              renders a scripted list of views / feature comparisons to
//                          screenshots/ and exits
//   --benchmark <seconds>  flies the cinematic path with V-Sync off and writes frame-time,
//                          GPU-pass, CPU, RAM and VRAM statistics to benchmark/
//   --width W --height H, --fullscreen, --vsync, --gldebug
#include "anim/Animator.h"
#include "audio/EngineSound.h"
#include "core/Input.h"
#include "core/Timer.h"
#include "diag/Profiler.h"
#include "physics/PhysicsWorld.h"
#include "render/Renderer.h"
#include "render/TextOverlay.h"
#include "scene/Camera.h"
#include "scene/Scene.h"
#include "showcase/Car.h"
#include "showcase/VillaScene.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace sv {

struct AppOptions {
    int width = 1600, height = 900;
    bool fullscreen = false;
    bool vsync = true;
    bool glDebug = false;
    bool capture = false;
    double benchmarkSeconds = 0.0;
    std::string benchmarkLabel = "default";
    std::string captureOnly;
    int benchmarkView = -1;
    bool benchmarkDrive = false;   // --drive: benchmark while the car laps the loop road (autopilot)
    std::string recordDir;
    bool edgeTest = false;            // --edgetest (Phase 6 hotfix): drive off / onto the paving edges, log the suspension
    bool garageTest = false;          // --garage: scripted drive in, door cycle, obstruction, reverse out (log + exit, or --record)
    bool noInterp = false;
    std::string engineSweep;           // --engine-sweep OUT.wav: render a scripted rev sweep (audio check) and exit            // --no-interp: no render interpolation of the car (diagnostics)
    bool entryTest = false;           // --entrytest (Phase 6 hotfix): frames right after getting into the car
    bool keytest = false;             // --keytest: scripted key presses through the GLUT callbacks
    std::vector<std::string> looks;   // --look "ex,ey,ez;tx,ty,tz;fov;phase;name" (repeatable): quick shots
    int quality = -1;                 // --quality low|medium|high|ultra (default High)            // --record DIR: offline walkthrough frames (JPEG, 30 fps)           // --view N: benchmark a fixed viewpoint instead of the tour          // --only <text>: capture just the shots whose name contains it
};

class Application {
public:
    explicit Application(const AppOptions& o) : m_opt(o) {}
    int run(int argc, char** argv);

private:
    // GLUT callbacks
    static void sDisplay();
    static void sIdle();
    static void sReshape(int w, int h);
    static void sKeyDown(unsigned char k, int x, int y);
    static void sKeyUp(unsigned char k, int x, int y);
    static void sSpecialDown(int k, int x, int y);
    static void sSpecialUp(int k, int x, int y);
    static void sMouse(int button, int state, int x, int y);
    static void sMotion(int x, int y);
    static void sWheel(int wheel, int dir, int x, int y);
    static void sClose();
    friend struct Win32Keyboard;   // keyboard-layout independent key messages (Application.cpp)

    bool initGL();
    bool initScene();
    void drawLoading(float fraction, const std::string& stage);
    void frame();
    void update(float dt);
    void drawOverlay();
    void onKey(unsigned char k);
    void onSpecial(int k);
    void onMouseMove(int x, int y);
    void toast(const std::string& msg);
    void setVSync(bool on);
    void interact();
    void toggleInteractive(const std::string& key);
    void startTour();
    // Phase 5: driving, Smart Home panel, context actions
    void enterCar();
    void exitCar();
    void remoteOpen();                 // gate / garage remote (R while driving or near them)
    void drawPanel(TextOverlay& o);
    void panelRows(std::vector<int>& rows) const;
    bool panelClick(int x, int y);
    void syncSwitches();
    bool nearCar() const;
    void stopTour(const char* message);
    void releaseAllInput();        // focus lost: nothing may stay held
    void stepRecording();
    void shutdown();

    // capture / benchmark
    struct Shot {
        std::string file;
        std::function<void()> setup;
        int frames = 12;
    };
    void buildCaptureScript();
    void buildKeyTest();
    void buildEntryTest();
    void stepCapture();
    void stepBenchmark(double dt);
    void writeBenchmark();
    void writeValidationReport();
    void resetDefaults();

    AppOptions m_opt;
    Input m_in;
    Timer m_clock;
    double m_time = 0.0;
    double m_startupSeconds = 0.0;
    bool m_firstFrame = true;
    bool m_running = true;

    std::unique_ptr<Renderer> m_renderer;
    std::unique_ptr<TextOverlay> m_overlay;
    Scene m_scene;
    Animator m_animator;
    Camera m_camera;
    VillaScene m_villa;
    int m_bookmark = 0;
    PhysicsWorld m_physics;
    CarController m_car;
    bool m_driving = false;
    bool m_audio = false;
    bool m_showPanel = false;
    int m_panelSel = 0;
    struct PanelHit { float y0, y1, x0, x1; int item; };
    std::vector<PanelHit> m_panelHits;

    // UI state
    bool m_showHelp = false, m_showStats = false, m_mouseCaptured = false;
    bool m_developerMode = false;
    std::string m_toast;
    double m_toastTime = -10.0;
    int m_lastMouseX = 0, m_lastMouseY = 0;
    int m_pressX = 0, m_pressY = 0;   // where the left button went down (click vs drag)
    bool m_leftDragged = false;
    unsigned char m_vkKey[256] = {};  // character each held virtual key was reported as
    bool m_haveMouse = false;
    int m_hover = -1;
    int m_winW = 0, m_winH = 0;

    FrameStats m_fpsWindow;     // last ~1 s for the on-screen counter
    double m_fpsAccum = 0.0;
    int m_fpsFrames = 0;
    double m_shownFps = 0.0, m_shownMs = 0.0;
    SystemStats m_sys;
    SystemSnapshot m_sysSnap;
    double m_sysTimer = 0.0;

    // capture
    std::vector<Shot> m_shots;
    size_t m_shotIndex = 0;
    int m_shotFrame = 0;
    float m_lockedExposure = 1.0f;
    bool m_captureOverlay = false;   // show the UI in this capture shot
    std::string m_captureDir;
    int m_recordFrame = -1;
    std::vector<audio::EngineControl> m_engineTrack;   // --record: engine state per frame -> engine.wav
    double m_recordTime = 0.0;

    // benchmark
    double m_benchTime = 0.0;
    int m_autoWaypoint = 0;
    void stepAutopilot();
    // --garage: scripted garage test / demo (Phase 6)
    void stepGarage(double dt);
    void stepEdge(double dt);
    int m_edgeRun = -1, m_edgeFrame = 0;
    struct EdgeStats { float minVy = 0, maxAcc = 0, maxPitch = 0, maxRoll = 0, y0 = 0, minY = 1e9f, maxY = -1e9f; int airFrames = 0; } m_edge;
    int m_garagePhase = 0;
    double m_garageClock = 0.0, m_garagePhaseTime = 0.0;
    glm::vec3 m_garageRef{0.0f};
    float m_garageMaxDisp[3] = {0.0f, 0.0f, 0.0f};   // car displacement during: door close, door open, obstructed close
    int m_obstructions = 0;
    struct Smooth { glm::vec3 p[2]{}; int n = 0; double sum2 = 0.0; float max = 0.0f; int samples = 0; void add(const glm::vec3& x); };
    Smooth m_carSmooth, m_camSmooth, m_carVert;
    FrameStats m_benchFrames;
    std::vector<std::vector<GpuProfiler::Result>> m_benchGpu;
    std::vector<SystemSnapshot> m_benchSys;
    double m_benchSysTimer = 0.0;
    int m_glErrorsAtEnd = 0;
};

} // namespace sv
