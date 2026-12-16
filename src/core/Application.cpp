#include "core/Application.h"

#include "audio/Audio.h"
#include "core/Progress.h"
#include "core/Log.h"
#include "core/Paths.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <iterator>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <windows.h>

namespace sv {
namespace villa { const std::vector<glm::vec3>& mountainRoute(); bool onEstateRoad(float x, float z); }

static Application* g_app = nullptr;

// ---------------------------------------------------------------------------------
// GLUT callback trampolines
// ---------------------------------------------------------------------------------
void Application::sDisplay() { if (g_app) g_app->frame(); }
void Application::sIdle() {
    // Hidden windows get no display events. Drive the same loop from idle instead.
    if (g_app && g_app->m_opt.offscreen) sDisplay();
    else glutPostRedisplay();
}
void Application::sReshape(int w, int h) {
    if (!g_app || g_app->m_opt.offscreen) return;
    g_app->m_winW = w; g_app->m_winH = h;
    if (g_app->m_renderer) g_app->m_renderer->resize(w, h);
}
static unsigned char normaliseKey(unsigned char k) {
    if (k >= 1 && k <= 26 && k != 8 && k != 9 && k != 13) k = static_cast<unsigned char>(k + 96);   // Ctrl+letter
    if (k >= 'A' && k <= 'Z') k = static_cast<unsigned char>(k + 32);
    return k;
}
// ---------------------------------------------------------------------------------
// Keyboard-layout independence (Win32)
//
// FreeGLUT reports a key press as the CHARACTER the active keyboard layout types
// (WM_CHAR, cast to char) and the release as ToAscii() of the key. With a non-Latin
// layout both are wrong: on Arabic (101) the W key types U+0635, which the cast
// truncates to 0x35 = '5' (so W toggled the balcony slider and never walked), and the
// release then reports a different character, leaving '5' stuck "down".
//
// The fix subclasses the FreeGLUT window procedure and corrects the messages before
// FreeGLUT sees them, so the GLUT keyboard callbacks below stay the single input path:
//   * letters and digits are dispatched as the Latin character of their virtual-key
//     code (Windows keeps VK 'A'-'Z' / '0'-'9' at the key label on Latin layouts and at
//     the US position on other layouts, exactly like Ctrl+S shortcuts); the layout's
//     own WM_CHAR for that key is dropped;
//   * any other non-ASCII character is mapped by virtual key or dropped, never truncated;
//   * each release clears exactly the character its press reported (m_vkKey);
//   * losing focus releases every key and button (no endless walking after Alt+Tab).
// ---------------------------------------------------------------------------------
struct Win32Keyboard {
    static inline WNDPROC glutProc = nullptr;
    static inline WPARAM msgVk = 0;          // virtual key of the message being dispatched
    static inline bool dropChar = false;     // WM_CHAR of a key already dispatched by VK

    static unsigned char latin(WPARAM vk) {
        if (vk >= 'A' && vk <= 'Z') return static_cast<unsigned char>(vk + 32);
        if (vk >= '0' && vk <= '9') return static_cast<unsigned char>(vk);
        switch (vk) {
            case VK_OEM_3: return '`';
            case VK_OEM_PLUS: return '=';
            case VK_OEM_MINUS: return '-';
            default: return 0;
        }
    }
    static LRESULT CALLBACK proc(HWND h, UINT msg, WPARAM w, LPARAM l) {
        switch (msg) {
            case WM_KEYDOWN: case WM_SYSKEYDOWN:
                msgVk = w;
                if (static bool first = true; first) {
                    first = false;
                    LOG_INFO("keyboard: first key press with layout %04x",
                             static_cast<unsigned>(reinterpret_cast<uintptr_t>(GetKeyboardLayout(0)) & 0xFFFF));
                }
                dropChar = (w >= 'A' && w <= 'Z') || (w >= '0' && w <= '9');
                if (dropChar) CallWindowProcW(glutProc, h, WM_CHAR, latin(w), l);   // FreeGLUT -> sKeyDown
                break;
            case WM_CHAR: case WM_SYSCHAR:
                if (dropChar) {
                    static bool logged = false;
                    if (!logged && w >= 0x80) { logged = true; LOG_INFO("keyboard: layout typed U+%04X, read as '%c'", static_cast<unsigned>(w), static_cast<char>(latin(msgVk))); }
                    return 0;
                }
                if (w >= 0x80) {
                    unsigned char c = latin(msgVk);
                    static bool logged = false;
                    if (!logged) { logged = true; LOG_INFO("keyboard: layout typed U+%04X, read as '%c'", static_cast<unsigned>(w), c ? c : '?'); }
                    if (!c) return 0;
                    w = c;
                }
                break;
            case WM_KEYUP: case WM_SYSKEYUP:
                msgVk = w;
                break;
            case WM_KILLFOCUS:
                if (g_app) g_app->releaseAllInput();
                break;
            default: break;
        }
        return CallWindowProcW(glutProc, h, msg, w, l);
    }
    static void install() {
        HWND hwnd = WindowFromDC(wglGetCurrentDC());   // the FreeGLUT window owning the GL context
        if (!hwnd) { LOG_WARN("keyboard: window handle not found, layout translation disabled"); return; }
        glutProc = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&proc)));
        HKL layout = GetKeyboardLayout(0);
        LOG_INFO("keyboard: layout %04x, keys read by virtual-key code (layout independent)",
                 static_cast<unsigned>(reinterpret_cast<uintptr_t>(layout) & 0xFFFF));
    }
};

void Application::sKeyDown(unsigned char k, int, int) {
    if (!g_app) return;
    k = normaliseKey(k);
    if (Win32Keyboard::msgVk < 256) g_app->m_vkKey[Win32Keyboard::msgVk] = k;
    bool wasDown = g_app->m_in.keyDown[k];
    g_app->m_in.keyDown[k] = true;
    if (!wasDown) g_app->onKey(k);
}
void Application::sKeyUp(unsigned char k, int, int) {
    if (!g_app) return;
    k = normaliseKey(k);
    WPARAM vk = Win32Keyboard::msgVk;
    if (vk < 256 && g_app->m_vkKey[vk]) { k = g_app->m_vkKey[vk]; g_app->m_vkKey[vk] = 0; }
    g_app->m_in.keyDown[k] = false;
}
void Application::releaseAllInput() {
    m_in = Input{};
    std::fill(std::begin(m_vkKey), std::end(m_vkKey), static_cast<unsigned char>(0));
    if (m_mouseCaptured) { m_mouseCaptured = false; glutSetCursor(GLUT_CURSOR_INHERIT); }
}
void Application::sSpecialDown(int k, int, int) {
    if (!g_app || k < 0 || k >= 512) return;
    bool wasDown = g_app->m_in.specialDown[k];
    g_app->m_in.specialDown[k] = true;
    if (!wasDown) g_app->onSpecial(k);
}
void Application::sSpecialUp(int k, int, int) {
    if (!g_app || k < 0 || k >= 512) return;
    g_app->m_in.specialDown[k] = false;
}
void Application::sMouse(int button, int state, int x, int y) {
    if (!g_app) return;
    int b = button == GLUT_LEFT_BUTTON ? 0 : button == GLUT_MIDDLE_BUTTON ? 1 : button == GLUT_RIGHT_BUTTON ? 2 : -1;
    if (b >= 0) g_app->m_in.mouseDown[b] = state == GLUT_DOWN;
    if (button == 3 && state == GLUT_DOWN) g_app->m_in.wheel += 1.0f;   // wheel on some GLUT builds
    if (button == 4 && state == GLUT_DOWN) g_app->m_in.wheel -= 1.0f;
    // Left button: drag to look, click (no drag) to use the door/slider under the crosshair.
    if (b == 0 && state == GLUT_DOWN) { g_app->m_pressX = x; g_app->m_pressY = y; g_app->m_leftDragged = false; }
    if (b == 0 && state == GLUT_DOWN && g_app->m_wakeT >= 0.0f) g_app->m_wakeSkip = true;   // a click skips the wake-up
    if (b == 0 && state == GLUT_UP && !g_app->m_leftDragged && g_app->m_showPanel && g_app->panelClick(x, y)) {
        // a Smart Home panel row was clicked
    } else if (b == 0 && state == GLUT_UP && !g_app->m_leftDragged && g_app->m_camera.mode() == Camera::Mode::FirstPerson &&
               g_app->m_hover >= 0)
        g_app->interact();
    g_app->m_lastMouseX = x; g_app->m_lastMouseY = y; g_app->m_haveMouse = true;
}
void Application::sMotion(int x, int y) { if (g_app) g_app->onMouseMove(x, y); }
void Application::sWheel(int, int dir, int, int) { if (g_app) g_app->m_in.wheel += static_cast<float>(dir); }
void Application::sClose() { if (g_app) g_app->shutdown(); }

// ---------------------------------------------------------------------------------
// Initialisation
// ---------------------------------------------------------------------------------
int Application::run(int argc, char** argv) {
    g_app = this;
    Timer startup;
    // Ask Windows for real pixels (otherwise a 150 % display scale would blur the image).
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    m_opt.offscreen = m_opt.offscreen && (m_opt.benchmarkSeconds > 0.0 || !m_opt.recordDir.empty() || m_opt.capture || m_opt.cinematic);
    glutInit(&argc, argv);
    // Modern OpenGL through FreeGLUT: request a 4.5 CORE profile context (no fixed-function API).
    glutInitContextVersion(4, 5);
    glutInitContextProfile(GLUT_CORE_PROFILE);
    glutInitContextFlags(GLUT_FORWARD_COMPATIBLE | (m_opt.glDebug ? GLUT_DEBUG : 0));
    glutInitDisplayMode(GLUT_RGBA | GLUT_DOUBLE);   // depth lives in our own framebuffers
    glutSetOption(GLUT_ACTION_ON_WINDOW_CLOSE, GLUT_ACTION_GLUTMAINLOOP_RETURNS);
    glutInitWindowSize(m_opt.width, m_opt.height);
    int sw = glutGet(GLUT_SCREEN_WIDTH), sh = glutGet(GLUT_SCREEN_HEIGHT);
    glutInitWindowPosition(std::max(0, (sw - m_opt.width) / 2), std::max(0, (sh - m_opt.height) / 2 - 20));
    if (m_opt.offscreen) glutInitWindowPosition(sw + 10, sh + 10);
    glutCreateWindow("Smart Villa - OpenGL");
    if (m_opt.offscreen) glutHideWindow();
    // Phase 7: interactive sessions open fullscreen at the display's native resolution (the
    // process is per-monitor DPI aware, so these are real pixels); F11 leaves / re-enters it.
    // Automated runs (capture, tests, benchmark, recording) keep their fixed window size.
    const bool automated = m_opt.capture || m_opt.benchmarkSeconds > 0.0 || !m_opt.recordDir.empty() || m_opt.garageTest ||
                           m_opt.edgeTest || !m_opt.looks.empty() || m_opt.keytest || m_opt.entryTest || m_opt.cinematicRun();
    // FreeGLUT applies glutFullScreen() lazily (on the next event pump), so the window is
    // still at its windowed size right after the call: the renderer and UI used to be built
    // at 1600x900 and the resize to full screen was lost (no reshape callback yet), leaving a
    // 1600x900 image in the corner of the screen. Now the callbacks exist first and events
    // are pumped until the window really covers the screen, before anything is sized.
    glutDisplayFunc([] {});
    glutReshapeFunc(sReshape);
    if (!m_opt.offscreen && (m_opt.fullscreen || (!automated && !m_opt.windowed))) {
        glutFullScreen();
        for (int i = 0; i < 100; ++i) {
            glutMainLoopEvent();
            if (glutGet(GLUT_WINDOW_WIDTH) == sw && glutGet(GLUT_WINDOW_HEIGHT) == sh) break;
            Sleep(10);
        }
        LOG_INFO("fullscreen: window %dx%d, screen %dx%d", glutGet(GLUT_WINDOW_WIDTH), glutGet(GLUT_WINDOW_HEIGHT), sw, sh);
    }

    if (!initGL()) return 1;
    if (!m_opt.offscreen) Win32Keyboard::install();
    m_winW = m_opt.offscreen ? m_opt.width : glutGet(GLUT_WINDOW_WIDTH);
    m_winH = m_opt.offscreen ? m_opt.height : glutGet(GLUT_WINDOW_HEIGHT);

    // while the scene loads only the loading screen draws (input callbacks come after)
    glutDisplayFunc([] {});
    m_renderer = std::make_unique<Renderer>();
    m_renderer->settings.taa = m_opt.taa;
    if (!m_renderer->init(m_winW, m_winH)) { LOG_ERROR("renderer init failed"); return 1; }
    m_overlay = std::make_unique<TextOverlay>();
    if (!m_overlay->init(std::max(17.0f, m_winH / 46.0f))) LOG_WARN("overlay unavailable");
    {
        double last = -1.0;
        loading::handler() = [this, last](float f, const std::string& stage) mutable {
            double now = Timer::nowSeconds();
            if (last >= 0.0 && now - last < 0.05 && f < 1.0f) return;
            last = now;
            drawLoading(f, stage);
            glutMainLoopEvent();   // keep the window responsive (paint, move, close)
        };
        loading::report(0.0f, "Starting");
    }
    if (!initScene()) return 1;
    loading::report(1.0f, "Ready");
    loading::handler() = nullptr;

    if (!m_opt.offscreen) glutDisplayFunc(sDisplay);
    glutIdleFunc(sIdle);
    glutReshapeFunc(sReshape);
    glutKeyboardFunc(sKeyDown);
    glutKeyboardUpFunc(sKeyUp);
    glutSpecialFunc(sSpecialDown);
    glutSpecialUpFunc(sSpecialUp);
    glutMouseFunc(sMouse);
    glutMotionFunc(sMotion);
    glutPassiveMotionFunc(sMotion);
    glutMouseWheelFunc(sWheel);
    glutCloseFunc(sClose);
    glutIgnoreKeyRepeat(1);

    setVSync(m_opt.benchmarkSeconds > 0.0 ? false : m_opt.vsync);
    if (m_opt.capture) buildCaptureScript();
    // Interactive sessions open with the controls panel (H / F1 hides it); automated runs never show it.
    m_showHelp = !m_opt.capture && m_opt.benchmarkSeconds <= 0.0 && m_opt.recordDir.empty() && !m_opt.cinematic;
    if (interactiveSession() && !m_opt.cinematic) startWake();   // Phase 7: every interactive session begins in bed
    if (m_opt.cinematic) {
        const DayPhase p = dayPhaseFromName(m_opt.phase);
        m_villa.setPhase(m_scene, p, 0.0f);
        if (!m_opt.cinematicRun()) replaySilentHill();
    }
    if (m_opt.rain) m_rainTarget = m_rain = m_wet = 1.0f;
    m_startupSeconds = startup.elapsed();
    LOG_INFO("startup (window + GL + assets + IBL) took %.2f s", m_startupSeconds);
    m_clock.tick();
    glutMainLoop();
    LOG_INFO("main loop exited");
    return logErrorCount() > 0 ? 2 : 0;
}

bool Application::initGL() {
    glewExperimental = GL_TRUE;
    GLenum err = glewInit();
    if (err != GLEW_OK) {
        LOG_ERROR("glewInit failed: %s", reinterpret_cast<const char*>(glewGetErrorString(err)));
        return false;
    }
    while (glGetError() != GL_NO_ERROR) {}   // GLEW's core-profile probe leaves a harmless INVALID_ENUM
    LOG_INFO("OpenGL %s | GLSL %s", glGetString(GL_VERSION), glGetString(GL_SHADING_LANGUAGE_VERSION));
    LOG_INFO("GL_RENDERER: %s | GL_VENDOR: %s", glGetString(GL_RENDERER), glGetString(GL_VENDOR));
    LOG_INFO("GPU: %s (%s)", glGetString(GL_RENDERER), glGetString(GL_VENDOR));
    GLint major = 0, minor = 0, profile = 0;
    glGetIntegerv(GL_MAJOR_VERSION, &major);
    glGetIntegerv(GL_MINOR_VERSION, &minor);
    glGetIntegerv(GL_CONTEXT_PROFILE_MASK, &profile);
    LOG_INFO("context %d.%d %s profile", major, minor, (profile & GL_CONTEXT_CORE_PROFILE_BIT) ? "core" : "compatibility");
    if (major < 4 || (major == 4 && minor < 5)) {
        LOG_ERROR("OpenGL 4.5 is required");
        return false;
    }
    if (installGLDebugOutput()) LOG_INFO("KHR_debug output enabled (debug context)");
    return true;
}

// Start-up loading screen: title, the current stage and a progress bar, drawn straight
// into the window (the renderer's targets are not in use yet).
void Application::drawLoading(float f, const std::string& stage) {
    const int w = m_renderer->width(), h = m_renderer->height();
    m_renderer->beginOverlay();   // the LDR target (blend on), presented below
    glDisable(GL_SCISSOR_TEST);
    glClearColor(0.03f, 0.035f, 0.04f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    if (m_overlay) {
        TextOverlay& o = *m_overlay;
        const float W = static_cast<float>(w), H = static_cast<float>(h), lh = o.lineHeight();
        const glm::vec4 text(0.93f, 0.92f, 0.90f, 1.0f), dim(0.62f, 0.61f, 0.60f, 1.0f), accent(0.95f, 0.78f, 0.45f, 1.0f);
        o.begin(w, h);
        const std::string title = "SMART VILLA", sub = "coastal estate  -  OpenGL 4.5";
        o.text((W - o.measure(title)) * 0.5f, H * 0.42f, title, text);
        o.text((W - o.measure(sub)) * 0.5f, H * 0.42f + lh * 1.3f, sub, dim);
        const float bw = std::min(W * 0.4f, 640.0f), bx = (W - bw) * 0.5f, by = H * 0.42f + lh * 3.2f, bh = std::max(4.0f, lh * 0.22f);
        o.rect(bx, by, bw, bh, glm::vec4(0.16f, 0.16f, 0.17f, 1.0f));
        o.rect(bx, by, bw * std::clamp(f, 0.0f, 1.0f), bh, accent);
        char pct[16];
        std::snprintf(pct, sizeof(pct), "%d%%", static_cast<int>(std::round(std::clamp(f, 0.0f, 1.0f) * 100.0f)));
        o.text(bx, by + bh + lh * 0.6f, stage, dim);
        o.text(bx + bw - o.measure(pct), by + bh + lh * 0.6f, pct, dim);
        o.end();
    }
    static bool shot = false;   // SV_LOADING_SHOT=1: save one loading frame (documentation)
    if (!shot && f >= 0.4f && std::getenv("SV_LOADING_SHOT")) {
        shot = true;
        m_renderer->saveScreenshot(paths::output("screenshots") + "p5_loading.png");
    }
    m_renderer->blitToWindow();
    glutSwapBuffers();
}

// Phase 9: now and then the wind takes a leaf off one of the maples near the viewer. It flutters down
// on the same wind that moves the trees, is caught by the air behind a passing car, and is gone once
// it has lain on the ground for a moment. At most 48 sprites; none where no maple stands nearby.
void Application::updateLeaves(float dt) {
    if (dt <= 0.0f || m_scene.leafTrees.empty()) return;
    auto rnd = [this] { m_leafSeed = m_leafSeed * 1664525u + 1013904223u; return static_cast<float>(m_leafSeed >> 8) / 16777216.0f; };
    const glm::vec3 eye = m_camera.position();
    const glm::vec2 wind = m_renderer->wind();
    const float strength = glm::length(wind);
    m_leafClock -= dt * strength;
    if (m_leafClock <= 0.0f && m_leaves.size() < 48) {
        m_leafClock = 0.10f + 0.35f * rnd();
        for (int tries = 0; tries < 24; ++tries) {
            const glm::vec4& t = m_scene.leafTrees[static_cast<size_t>(rnd() * 0.99999f * m_scene.leafTrees.size())];
            const glm::vec2 d(t.x - eye.x, t.z - eye.z);
            if (glm::dot(d, d) > 45.0f * 45.0f) continue;
            const float an = 6.2831853f * rnd(), r = 1.8f * std::sqrt(rnd());
            const glm::vec3 tones[3] = {{0.42f, 0.17f, 0.025f}, {0.46f, 0.29f, 0.04f}, {0.30f, 0.06f, 0.025f}};
            m_leaves.push_back({glm::vec3(t.x + std::cos(an) * r, t.y + t.w * (0.45f + 0.4f * rnd()), t.z + std::sin(an) * r), glm::vec3(0.0f),
                                (rnd() - 0.5f) * 5.0f, 6.2831853f * rnd(), 0.032f + 0.022f * rnd(), 0.0f, tones[static_cast<int>(rnd() * 2.999f)]});
            break;
        }
    }
    for (size_t i = 0; i < m_leaves.size();) {
        FallingLeaf& l = m_leaves[i];
        const float ground = m_scene.terrainHeight ? m_scene.terrainHeight(l.p.x, l.p.z) + 0.03f : 0.0f;
        l.age += dt;
        if (l.p.y > ground) {
            const float ph = l.phase + l.age * 3.4f;
            glm::vec3 air(wind.x * 1.5f + 0.7f * std::sin(ph), -0.95f + 0.45f * std::cos(2.0f * ph), wind.y * 1.5f + 0.7f * std::cos(ph * 0.83f));
            const glm::vec3 d = l.p - m_trailLast;
            const float dist2 = glm::dot(d, d);
            if (m_trailInit && dist2 < 36.0f) air += m_draft * (0.5f * std::exp(-dist2 / 9.0f)) + glm::vec3(0.0f, 0.12f * glm::length(m_draft) * std::exp(-dist2 / 9.0f), 0.0f);
            l.v += (air - l.v) * (1.0f - std::exp(-dt * 3.0f));
            l.p += l.v * dt;
            if (l.p.y <= ground) { l.p.y = ground; l.age = 1000.0f; }
        }
        if (l.age > 1004.0f || (l.age > 30.0f && l.age < 900.0f) || glm::distance(l.p, eye) > 60.0f) { m_leaves[i] = m_leaves.back(); m_leaves.pop_back(); continue; }
        ++i;
    }
    for (const FallingLeaf& l : m_leaves) {
        const bool down = l.age >= 1000.0f;
        const float a = l.phase + (down ? 0.0f : l.age * l.spin), b = down ? 0.12f : 0.9f * std::sin(l.phase + l.age * 3.4f);
        const glm::vec3 u(std::cos(a) * std::cos(b), std::sin(b), std::sin(a) * std::cos(b)), v = glm::normalize(glm::cross(u, glm::vec3(0.18f, 1.0f, 0.1f)));
        FxSprite s;
        s.posSize = glm::vec4(l.p, l.size);
        s.color = glm::vec4(l.color, down ? std::clamp(1004.0f - l.age, 0.0f, 1.0f) : std::min(l.age * 3.0f, 1.0f));
        s.axisU = glm::vec4(u * l.size, static_cast<float>(FxKind::Leaf));
        s.axisV = glm::vec4(v * l.size, l.phase);
        m_renderer->effects.push_back(s);
    }
}

bool Application::initScene() {
    if (!m_villa.build(m_scene, m_animator, m_renderer->textures())) return false;
    m_villa.setPhase(m_scene, DayPhase::Day, 0.0f);
    if (!m_renderer->loadEnvironment(m_scene)) return false;
    loading::report(0.93f, "Physics: collision, doors and the car");
    for (LightGroup& g : m_scene.groups) g.level = g.on ? 1.0f : 0.0f;
    // Phase 5: Jolt physics - static world, kinematic doors, the walker and the car
    if (m_physics.init()) {
        Timer t;
        m_animator.update(0.0f, m_scene);   // doors at their initial pose
        m_physics.buildStatic(m_scene, m_animator, m_scene.terrainHeight);
        m_physics.buildKinematic(m_animator);
        m_camera.walker = [this](const glm::vec3& v, float dt) { return m_physics.moveCharacter(v, dt); };
        m_camera.placeWalker = [this](const glm::vec3& feet) { m_physics.placeCharacter(feet); };
        if (m_villa.carNode) m_car.bind(m_scene, m_villa.carNode, m_physics, m_villa.groupCar, &m_renderer->textures());
        for (int i = 0; i < 30; ++i) { m_car.update(1.0f / 60.0f, m_in, false, m_scene); m_physics.step(1.0f / 60.0f); }   // settle on its springs
        LOG_INFO("physics world built in %.2f s", t.elapsed());
    } else {
        LOG_WARN("physics unavailable: walking uses the Phase 4 collision, the car stays parked");
    }
    if (m_physics.ready() && m_car.bound())   // Phase 9.1: the board's centre is 0.66 m above the mist's
        m_sh.bind(&villa::mountainRoute(), m_scene.terrainHeight, m_scene.mist.centre + glm::vec3(0.0f, 0.66f, 0.0f));
    // sound only in interactive sessions (automated runs stay silent and never open a device)
    if (!m_opt.capture && m_opt.benchmarkSeconds <= 0.0 && m_opt.recordDir.empty() && !m_opt.keytest && m_opt.looks.empty() && !m_opt.cinematicRun())
        m_audio = audio::init();
    if (m_opt.cinematicRun()) m_audio = audio::initOffline();   // Phase 9.1: the full mix without a device
    const CameraBookmark& b = m_scene.bookmarks[0];
    m_camera.setPose(b.position, b.yawDeg, b.pitchDeg);
    m_camera.flyTo(b, 0.01f);
    LOG_INFO("textures: %zu, ~%.0f MB GPU; render targets ~%.0f MB", m_renderer->textures().count(),
             m_renderer->textures().totalGpuBytes() / 1048576.0, m_renderer->estimatedTargetBytes() / 1048576.0);
    return true;
}

void Application::setVSync(bool on) {
    using SwapFn = BOOL(WINAPI*)(int);
    auto fn = reinterpret_cast<SwapFn>(wglGetProcAddress("wglSwapIntervalEXT"));
    if (fn) fn(on ? 1 : 0);
    m_opt.vsync = on;
}

void Application::shutdown() {
    if (!m_running) return;
    m_running = false;
    // Release GPU resources while the context is still current.
    m_overlay.reset();
    if (m_opt.cinematicRun() && !m_opt.recordDir.empty()) audio::writeOffline(m_opt.recordDir + "/engine.wav");
    if (m_audio) audio::shutdown();
    // --record: the engine soundtrack of the recorded frames (encode_video.py muxes it)
    if (!m_opt.recordDir.empty() && !m_engineTrack.empty() &&
        std::any_of(m_engineTrack.begin(), m_engineTrack.end(), [](const audio::EngineControl& c) { return c.on; }))
        audio::renderEngineTrack(m_engineTrack, 30.0f, paths::asset("audio"), m_opt.recordDir + "/engine.wav");
    m_physics.shutdown();
    m_scene.root = SceneNode("root");
    m_renderer.reset();
    LOG_INFO("shutdown complete, %d errors logged, %d GL debug messages", logErrorCount(), glDebugMessageCount());
}

// ---------------------------------------------------------------------------------
// Input
// ---------------------------------------------------------------------------------
void Application::onMouseMove(int x, int y) {
    if (m_mouseCaptured) {
        int cx = m_winW / 2, cy = m_winH / 2;
        if (x == cx && y == cy) return;   // event caused by our own warp
        m_in.mouseDelta += glm::vec2(x - cx, y - cy);
        glutWarpPointer(cx, cy);
        return;
    }
    // Any held button looks around (first person) or orbits/pans (orbit mode).
    if (m_in.mouseDown[0] && std::abs(x - m_pressX) + std::abs(y - m_pressY) > 4) m_leftDragged = true;
    if (m_haveMouse && (m_in.mouseDown[0] || m_in.mouseDown[2]))
        m_in.mouseDelta += glm::vec2(x - m_lastMouseX, y - m_lastMouseY);
    m_lastMouseX = x; m_lastMouseY = y; m_haveMouse = true;
    m_in.mousePos = glm::vec2(x, y);
}

void Application::toast(const std::string& msg) {
    m_toast = msg;
    m_toastTime = m_time;
    LOG_INFO("%s", msg.c_str());
}

void Application::interact() {
    if (m_hover < 0) return;
    toggleInteractive(m_animator.items()[m_hover].key);
}

// Paired elements move together (both curtains, both dining sliders): Animator::toggle.
void Application::toggleInteractive(const std::string& key) {
    Interactive* it = m_animator.toggle(key);
    if (!it) return;
    if (it->lightGroup >= 0) toast(it->name + (it->open() ? ": on" : ": off"));
    else toast(it->name + (it->open() ? (it->verbOn == "Open" ? ": opening" : ": on") : (it->verbOff == "Close" ? ": closing" : ": off")));
}

// Switch items show the state of their light group, whoever changed it (phase change,
// L key, panel, wall switch): copy the group state without firing the switch's side effects.
void Application::syncSwitches() {
    for (Interactive& it : m_animator.items()) {
        if (it.lightGroup < 0) continue;
        float v = m_scene.groups[it.lightGroup].on ? 1.0f : 0.0f;
        it.t = it.target = v;
    }
    // running water: loudness falls with distance from the nearest open tap / shower
    if (audio::active()) {
        float water = 0.0f;
        glm::vec3 ear = m_camera.position();
        for (const Interactive& it : m_animator.items()) {
            if (it.waterGain <= 0.0f || it.t <= 0.0f || !it.node) continue;
            glm::vec3 p = glm::vec3(it.node->world()[3]) - glm::vec3(0.0f, 1.0f, 0.0f);
            float d = glm::length(p - ear), f = std::clamp(1.0f - d / 8.0f, 0.0f, 1.0f);
            water = std::max(water, it.waterGain * it.t * f * f);
        }
        audio::setWater(water);
    }
}

// ---------------------------------------------------------------------------------
// Phase 7: waking up in the master bedroom
// ---------------------------------------------------------------------------------
// A first-person camera move, no body: lying on the left side of the king bed with the eyes
// closed while the clock radio plays, the eyes open with a few slow blinks, the torso sits
// up (the eye swings on an arc about the hips), the legs swing out to the left edge, and the
// player stands up beside the bed facing the balcony window. 7.2 s; Space / Enter / E /
// a movement key / a click plays the rest 8x faster. Every pose was checked against the bed,
// pillows, nightstand and walls with --look renders (the camera never enters a mesh).
namespace {
constexpr float kF1 = 3.6f;          // first-floor level
constexpr float kWakeLength = 7.2f;
float smoother(float x) { x = std::clamp(x, 0.0f, 1.0f); return x * x * x * (x * (x * 6.0f - 15.0f) + 10.0f); }
float segT(float t, float a, float b) { return std::clamp((t - a) / (b - a), 0.0f, 1.0f); }
const glm::vec3 kRadioSpeaker{2.91f, kF1 + 0.53f, 0.47f};
}

void Application::wakePose(float t, glm::vec3& pos, float& yaw, float& pitch) {
    // A: lying, head on the pillows, eyes towards the ceiling and the foot of the bed
    const glm::vec3 lie{3.62f, kF1 + 0.93f, 0.95f};
    // B: sitting up = rotating the head about the hips (z 1.60, y F1 + 0.63)
    const glm::vec2 hip{1.60f, kF1 + 0.63f};
    const glm::vec2 v0{lie.z - hip.x, lie.y - hip.y}, v1{-0.12f, 0.68f};
    const float a0 = std::atan2(v0.y, v0.x), a1 = std::atan2(v1.y, v1.x), r0 = glm::length(v0), r1 = glm::length(v1);
    const glm::vec3 sit{3.55f, hip.y + r1 * std::sin(a1), hip.x + r1 * std::cos(a1)};
    // C: turned to the left edge, D: standing beside the bed (eye at the walking height)
    const glm::vec3 edge{3.28f, kF1 + 1.28f, 1.62f}, stand{2.62f, kF1 + 1.62f, 1.70f};
    if (t < 2.4f) {
        float u = t / 2.4f;
        pos = lie + glm::vec3(0.0f, 0.006f * std::sin(t * 1.8f), 0.0f);   // breathing
        yaw = 172.0f + 4.0f * smoother(u);
        pitch = 58.0f - 18.0f * smoother(u);   // from the ceiling down towards the duvet
    } else if (t < 4.4f) {
        float u = smoother(segT(t, 2.4f, 4.4f));
        float a = a0 + (a1 - a0) * u, r = r0 + (r1 - r0) * u;
        pos = {lie.x + (sit.x - lie.x) * u, hip.y + r * std::sin(a), hip.x + r * std::cos(a)};
        yaw = 176.0f + 6.0f * u;
        pitch = 40.0f - 66.0f * smoother(std::pow(segT(t, 2.4f, 4.4f), 0.8f));
    } else if (t < 5.6f) {
        float u = smoother(segT(t, 4.4f, 5.6f));
        pos = sit + (edge - sit) * u;
        yaw = 182.0f + 76.0f * u;
        pitch = -26.0f - 6.0f * u;   // looking down to where the feet go
    } else {
        float u = segT(t, 5.6f, kWakeLength);
        float h = smoother(u), v = smoother((u - 0.25f) / 0.75f);   // lean forward first, then rise
        pos = {edge.x + (stand.x - edge.x) * h, edge.y + (stand.y - edge.y) * v, edge.z + (stand.z - edge.z) * h};
        yaw = 258.0f - 93.0f * smoother((u - 0.3f) / 0.7f);
        float lean = std::sin(std::clamp(u / 0.7f, 0.0f, 1.0f) * 3.14159265f);
        pitch = -32.0f + 26.0f * smoother(u) - 8.0f * lean;
    }
}

// eyelid closure 0 (open) .. 1 (shut): slow heavy blinks while waking, one quick one later
float Application::wakeLids(float t) {
    static const float k[][2] = {{0.0f, 1.0f}, {0.8f, 1.0f}, {1.4f, 0.5f}, {1.7f, 0.5f}, {1.9f, 0.95f}, {2.05f, 0.95f},
                                 {2.5f, 0.2f}, {2.9f, 0.15f}, {3.05f, 0.85f}, {3.25f, 0.0f}, {5.0f, 0.0f}, {5.08f, 0.9f},
                                 {5.2f, 0.0f}, {99.0f, 0.0f}};
    for (size_t i = 0; i + 1 < std::size(k); ++i)
        if (t < k[i + 1][0]) {
            float u = smoother((t - k[i][0]) / (k[i + 1][0] - k[i][0]));
            return k[i][1] + (k[i + 1][1] - k[i][1]) * u;
        }
    return 0.0f;
}

bool Application::interactiveSession() const {
    return !m_opt.capture && m_opt.benchmarkSeconds <= 0.0 && m_opt.recordDir.empty() && !m_opt.garageTest && !m_opt.edgeTest &&
           !m_opt.keytest && !m_opt.entryTest && m_opt.looks.empty() && !m_opt.cinematicRun();
}

void Application::startWake() {
    m_wakeT = 0.0f;
    m_wakeSkip = false;
    m_camera.setMode(Camera::Mode::FirstPerson);
    m_camera.noclip = false;
    m_camera.setFov(62.0f);
    glm::vec3 p;
    float yaw, pitch;
    wakePose(0.0f, p, yaw, pitch);
    m_camera.setPose(p, yaw, pitch);
    m_renderer->cameraCut();
    m_animator.set("radio", true);   // the alarm: John Denver from 1:42 on the bedside radio
    LOG_INFO("wake-up sequence started");
}

void Application::updateWake(float dt) {
    if (m_wakeT < 0.0f) return;
    if (!m_wakeHold) m_wakeT += dt * (m_wakeSkip ? 8.0f : 1.0f);
    if (m_wakeT >= kWakeLength && !m_wakeHold) { endWake(); return; }
    glm::vec3 p;
    float yaw, pitch;
    wakePose(std::min(m_wakeT, kWakeLength), p, yaw, pitch);
    m_camera.setPose(p, yaw, pitch);
    RenderSettings& s = m_renderer->settings;
    const float t = std::min(m_wakeT, kWakeLength);
    s.wakeLids = wakeLids(t);
    s.wakeDim = 0.55f * (1.0f - smoother(t / 3.5f));
    s.wakeBlur = 9.0f * (1.0f - smoother(t / 4.0f)) * m_renderer->height() / 1080.0f;
}

void Application::endWake() {
    glm::vec3 p;
    float yaw, pitch;
    wakePose(kWakeLength, p, yaw, pitch);
    m_camera.setMode(Camera::Mode::FirstPerson);
    m_camera.setPose(p, yaw, pitch);   // the walker is placed on the floor below on the next update
    m_wakeT = -1.0f;
    m_renderer->settings.wakeLids = m_renderer->settings.wakeDim = m_renderer->settings.wakeBlur = 0.0f;
    LOG_INFO("wake-up sequence %s: walking", m_wakeSkip ? "skipped" : "finished");
    toast("Good morning. The radio on the nightstand: look at it and press E to switch it off");
}

void Application::drawWake(TextOverlay& o, float W, float H) {
    // the eyelids, dim and blur are drawn per pixel by the tone-mapping pass (see updateWake)
    const float t = m_wakeT;
    if (t > 0.8f && !m_wakeSkip && !m_wakeHold) {
        const float lh = o.lineHeight(), pad = lh * 0.6f;
        const std::string msg = "Space  skip";
        o.text(W - o.measure(msg) - pad * 2, H - lh - pad, msg, glm::vec4(0.8f, 0.79f, 0.77f, 0.55f * std::min(1.0f, t - 0.8f)));
    }
}

// ---------------------------------------------------------------------------------
// Phase 9.1: the arrival at the town sign (SilentHill.h decides, this applies)
// ---------------------------------------------------------------------------------
void Application::replaySilentHill() {
    if (!m_sh.ready() || m_wakeT >= 0.0f) return;
    if (!audio::narrationAvailable()) toast("The narration file was not found: the sequence plays without it");
    if (m_camera.cinematicActive()) stopTour("");
    enterCar();
    if (!m_driving) return;
    const float v = m_opt.cinematicKmh > 0.0f ? m_opt.cinematicKmh / 3.6f : SilentHillEvent::cruise();
    glm::vec3 p;
    float yaw = 0.0f;
    m_sh.replay(p, yaw, 304.0f - std::max(0.0f, v - SilentHillEvent::cruise()) * 5.0f, v);
    audio::narrationStop(0.3f);
    m_car.park(p, yaw, v);
    m_car.clearEffects();
    m_car.resetCamera();
    m_wet = m_rain = m_rainTarget;
    m_showHelp = m_showPanel = false;
    m_toast.clear();
    m_renderer->cameraCut();
}

void Application::updateSilentHill(float dt) {
    if (!m_sh.ready()) return;
    // scripted runs other than its own are left alone (the drives of the test modes pass the sign)
    if (!interactiveSession() && !m_opt.cinematicRun()) return;
    bool touched = m_in.key(' ');
    for (char c : {'w', 'a', 's', 'd'}) touched |= m_in.key(c);
    for (int k : {GLUT_KEY_LEFT, GLUT_KEY_RIGHT, GLUT_KEY_UP, GLUT_KEY_DOWN}) touched |= m_in.specialDown[k];
    const SilentHillEvent::Car car{m_car.position(), m_car.forward(), m_car.speed()};
    const double heard = audio::narrationPlaying() ? audio::narrationTime() : -1.0;
    const SilentHillEvent::Events ev = m_sh.step(dt, car, m_driving, m_camera.position(), heard, touched);

    if (ev.entered && !m_sh.done()) {   // later visits: the fog only, the stereo plays on
        audio::narrationCue();   // decoded and waiting at 1:42 before it is needed
        if (audio::carMusicPlaying()) { m_shStereo = true; audio::carMusicPause(true, 3.5f); }
        LOG_INFO("silent hill: the fog begins (station %.0f)", m_sh.station());
    }
    if (ev.started) {
        audio::narrationPlay();
        if (audio::carMusicPlaying()) { m_shStereo = true; audio::carMusicPause(true, 1.2f); }
        m_shStereoIn = 0.0f;
        m_toast.clear();
        m_showHelp = m_showPanel = false;
        m_car.setLights(true);
        m_shSeat = m_car.cockpit();
        m_shHood = m_car.hood();
        if (m_shSeat) m_car.toggleView();        // out of the cabin with the car's own glide, the crane takes over there
        else if (m_shHood) m_car.toggleHood();
    }
    if (m_sh.cinematic() && audio::carMusicPlaying()) { m_shStereo = true; audio::carMusicPause(true, 0.6f); }   // never a song under the voice
    if (m_sh.cinematic() && m_sh.time() >= 47.7f && audio::narrationPlaying()) audio::narrationStop(2.2f);   // a pause between two sentences
    if (ev.finished) {
        if (ev.skipped) { audio::narrationStop(0.9f); m_renderer->invalidateHistory(); }
        if (m_shSeat) m_car.toggleView();
        else if (m_shHood) m_car.toggleHood();
        m_shSeat = m_shHood = false;
        m_shStereoIn = 3.0f;
        LOG_INFO("silent hill: %s, control returned at %.1f km/h (station %.1f, lateral %.2f)", ev.skipped ? "skipped" : "finished",
                 m_car.speedKmh(), m_sh.station(), m_sh.lateral());
    }
    if (ev.left) {
        if (m_shStereo && m_shStereoIn <= 0.0f && m_driving) m_shStereoIn = 0.01f;   // turned round before the sign
        LOG_INFO("silent hill: left the region");
    }
    if (m_shStereo && m_shStereoIn > 0.0f && !m_sh.cinematic() && (m_shStereoIn -= dt) <= 0.0f) {
        if (m_driving) audio::carMusicPause(false, 4.0f);
        m_shStereo = false;
    }

    if (m_sh.phase() == SilentHillEvent::Phase::PreRoll && m_sh.black() > 0.02f) m_car.clearEffects();   // set down rolling: the wheels spin up unseen
    for (LocalLight& l : m_scene.lights)   // the sign's lamps hold their own against the fog
        if (l.name == "sign lamp") {
            if (m_signLamp <= 0.0f) m_signLamp = l.intensity;
            l.intensity = m_signLamp * (1.0f + 0.45f * m_sh.fog());
        }

    m_car.setQuietTyres(m_sh.steering());
    // the pedals and the wheel; a hand-over in progress yields to the first key
    if (m_sh.steering()) {
        m_car.setAutopilot(true, m_sh.pedals().forward, m_sh.pedals().steer);
        m_car.setAutopilotBrake(m_sh.pedals().brake);
        m_shWheel = true;
    } else if (m_shWheel) {
        m_car.setAutopilot(false);
        m_shWheel = false;
    }
    // the mix: voice first; the engine fades further while the camera is away from the car
    const float away = m_sh.cinematic() ? std::clamp((glm::distance(m_camera.position(), m_car.position()) - 12.0f) / 30.0f, 0.0f, 1.0f) : 0.0f;
    const float voice = m_sh.cinematic() && m_sh.time() < 47.0f ? 1.0f : 0.0f;
    audio::setScene(voice + 0.4f * away, 0.9f * m_sh.fog());
}

void Application::viewSilentHill() {
    m_renderer->focusBlur = 0.0f;
    if (!m_sh.cinematic()) return;
    SilentHillEvent::Pose game;
    game.position = m_camera.position();
    game.rotation = glm::quat_cast(glm::transpose(glm::mat3(m_camera.view())));
    game.fov = m_camera.fovDeg();
    bool cut = false;
    const SilentHillEvent::Pose p = m_sh.view(game, cut);
    if (m_sh.viewWeight() <= 0.0f) return;
    const glm::vec3 f = p.rotation * glm::vec3(0, 0, -1), u = p.rotation * glm::vec3(0, 1, 0);
    const glm::vec3 level = glm::normalize(glm::cross(glm::normalize(glm::cross(f, glm::vec3(0, 1, 0))), f));
    m_camera.setPose(p.position, glm::degrees(std::atan2(f.x, -f.z)), glm::degrees(std::asin(std::clamp(f.y, -1.0f, 1.0f))),
                     glm::degrees(std::atan2(glm::dot(glm::cross(level, u), f), glm::dot(level, u))));
    m_camera.setFov(p.fov);
    m_renderer->focusDistance = m_sh.focusDistance();
    m_renderer->focusBlur = m_sh.blur();
    if (cut) m_renderer->invalidateHistory();
}

// --cinematic with --offscreen or --record DIR: the run-up, the sequence and ten seconds of driving
// after it, at a fixed step with the complete soundtrack, then exit.
void Application::stepCinematicRun(double dt) {
    m_shClock += dt;
    if (m_shTail < 0.0f && m_recordFrame < 0 && m_shClock >= 1.5 && m_sh.phase() == SilentHillEvent::Phase::Idle && !m_driving) {
        if (!m_opt.recordDir.empty()) { std::filesystem::create_directories(m_opt.recordDir); m_recordFrame = 0; }
        replaySilentHill();
        m_renderer->resetExposure();
        return;
    }
    if (!m_driving) return;
    static bool ran = false, sang = false;
    ran |= m_sh.cinematic();
    if (m_opt.cinematicSong > 0 && !sang && m_sh.station() >= m_opt.cinematicSongAt) { sang = true; carMusicKey(m_opt.cinematicSong - 1); }
    if (m_opt.cinematicSkipAt >= 0.0f && m_sh.cinematic() && m_sh.time() >= m_opt.cinematicSkipAt) { m_opt.cinematicSkipAt = -1.0f; onKey('\r'); }
    if (ran && m_sh.phase() == SilentHillEvent::Phase::Idle) {   // the player drives on: here the same controller, with a driver's hands
        m_sh.follow(static_cast<float>(dt), {m_car.position(), m_car.forward(), m_car.speed()});
        m_car.setAutopilot(true, m_sh.pedals().forward, m_sh.pedals().steer);
        m_car.setAutopilotBrake(m_sh.pedals().brake);
    }
    if (ran && !m_sh.cinematic()) m_shTail = std::max(m_shTail, 0.0f) + static_cast<float>(dt);
    static double next = 0.0;
    static float worst = 0.0f;
    worst = std::max(worst, std::abs(m_sh.lateral() - 1.75f));
    if (m_shClock >= next) {
        next = m_shClock + 1.0;
        const glm::vec3 e = m_camera.position();
        LOG_INFO("cinematic %5.1f s | t %5.2f voice %5.2f | station %.1f lateral %.2f (max off %.2f) %.1f km/h gear %d thr %.2f brk %.2f | fog %.2f rain %.2f wet %.2f | eye (%.1f, %.1f, %.1f) fov %.0f ev %.2f | song %s %.1f",
                 m_shClock, m_sh.cinematic() ? m_sh.time() : -1.0f, audio::narrationPlaying() ? audio::narrationTime() : -1.0, m_sh.station(), m_sh.lateral(), worst,
                 m_car.speedKmh(), m_car.gear(), m_sh.pedals().forward, m_sh.pedals().brake, m_sh.fog(), m_sh.rain(), m_wet, e.x, e.y, e.z, m_camera.fovDeg(),
                 std::log2(std::max(m_renderer->currentExposure(), 1e-9f)), audio::carMusicPlaying() ? "on" : "off", audio::carMusicPosition());
    }
    if (m_shTail > 10.0f) {
        LOG_INFO("cinematic run complete, %d frames", std::max(m_recordFrame, 0));
        glutLeaveMainLoop();
    }
}

// Per frame: where the radio is heard from, and the car stereo's listener
void Application::updateMusic() {
    if (!audio::active()) return;
    audio::update();
    const glm::vec3 ear = m_camera.position(), fwd = m_camera.forward();
    glm::vec3 to = kRadioSpeaker - ear;
    const float d = std::max(glm::length(to), 0.05f);
    // inside the bedroom: direct sound (1/d beyond 0.7 m) over a reverberant floor; outside it
    // the walls take the top end and ~10 dB (less through the open door), fading out by ~25 m
    const bool inRoom = ear.x > 1.15f && ear.x < 6.45f && ear.z > 0.15f && ear.z < 5.9f && ear.y > kF1 && ear.y < kF1 + 3.0f;
    float gain = 0.75f * std::min(1.0f, 0.7f / d) + 0.25f, muffle = 0.0f;
    if (!inRoom) {
        bool doorOpen = false;
        for (const Interactive& it : m_animator.items())
            if (it.key == "masterDoor" || it.key == "masterSlider") doorOpen |= it.t > 0.3f;
        gain *= doorOpen ? 0.45f : 0.3f;
        gain *= std::clamp(1.0f - (d - 4.0f) / 21.0f, 0.0f, 1.0f);
        muffle = doorOpen ? 0.55f : 0.85f;
    }
    glm::vec3 right = glm::normalize(glm::cross(fwd, glm::vec3(0, 1, 0)));
    float pan = glm::dot(to / d, right) * 0.8f * std::clamp(d / 0.5f, 0.0f, 1.0f);
    audio::radioPlace(gain, pan, muffle);
    audio::carMusicListener(m_driving ? 1.0f : 0.0f, m_driving && m_car.cockpit() ? 1.0f : 0.0f);
}

void Application::updateWeather(float dt) {
    const float before = m_rain;
    m_rain += std::clamp(m_rainTarget - m_rain, -dt / 6.0f, dt / 6.0f);
    const float falling = std::max(m_rain, m_sh.rain());
    // while the camera rides beside the wheel the road has a wet film; the pools stand once it is behind
    const float most = m_sh.cinematic() && m_sh.time() < 45.5f ? std::max(m_wet, 0.62f) : 1.0f;
    if (falling > 0.08f) m_wet = std::min(most, m_wet + dt / (m_sh.cinematic() ? 4.5f : 25.0f) * falling);
    else m_wet = std::max(0.0f, m_wet - dt / 60.0f);
    if ((before < 1.0f && m_rain >= 1.0f) || (before > 0.0f && m_rain <= 0.0f)) m_scene.probesDirty = true;   // light settled
    // how the camera moves (streak direction), smoothed over ~0.1 s
    const glm::vec3 eye = m_camera.position();
    if (m_havePrevEye && dt > 1e-4f) {
        glm::vec3 v = (eye - m_prevEye) / dt;
        if (glm::length(v) > 60.0f) v = glm::vec3(0.0f);   // a teleport, not motion
        m_eyeVel += (v - m_eyeVel) * std::min(1.0f, dt * 10.0f);
    }
    m_prevEye = eye;
    m_havePrevEye = true;
    Renderer::Weather& w = m_renderer->weather;
    const float rain = std::max(m_rain, m_sh.rain());   // Phase 9.1: the region's rain beside the Q key's
    w.region = m_sh.fog();
    w.headlights = m_car.lightsOn() ? 1.0f : 0.0f;
    m_car.setWetRoad(m_wet);
    w.rain = rain;
    w.wetness = m_wet;
    w.cameraVelocity = m_eyeVel;
    w.car = m_car.bound();
    if (w.car) w.carInv = glm::inverse(m_car.bodyMatrix());   // the driver's eye is at (0.37, 1.07, -0.10) in this frame
    {   // Phase 10: motion blur and a wet lens, for the driver's own cameras outside the car
        RenderSettings& rs = m_renderer->settings;
        const bool own = m_driving && !m_sh.cinematic() && m_sh.phase() != SilentHillEvent::Phase::PreRoll;
        const float v = std::abs(m_car.speed());
        rs.motionBlur = own && m_motionBlurOn ? std::clamp((v - 0.5f) / 4.0f, 0.0f, 1.0f) * (m_car.cockpit() ? 0.7f : 1.0f) : 0.0f;
        const float want = own && !m_car.cockpit() ? rain : 0.0f;   // under trees the leaves drip
        m_lens = own && !m_car.cockpit() ? m_lens + (want - m_lens) * std::min(1.0f, dt / (want > m_lens ? 1.8f : 5.0f)) : 0.0f;
        rs.lensDrops = m_lens;
        rs.lensWind = std::clamp(v / 32.0f, 0.0f, 1.0f);
    }
    if (audio::active()) {
        // under a roof (the cover map has a surface above the head): muffled; in the
        // driver's seat: the patter on the car roof
        float cover = m_renderer->rainCoverHeight(eye.x, eye.z);
        float indoor = !m_driving && cover > eye.y + 0.05f ? 1.0f : 0.0f;
        float inCar = m_driving && m_car.cockpit() ? 1.0f : 0.0f;
        audio::setRain(rain, indoor, inCar);
    }
}

static const char* noMusicReason() {
    return audio::active() ? "Music: no tracks in the Music folder" : "Music: no audio device";
}

void Application::carMusicKey(int track) {
    if (audio::musicTrackCount() == 0) { toast(noMusicReason()); return; }
    if (track >= audio::musicTrackCount()) return;
    audio::carMusicSelect(track);
    m_shStereo = false;
    toast("Music " + std::to_string(track + 1) + ": " + audio::musicTrackTitle(track));
}

bool Application::nearCar() const {
    if (!m_car.bound() || m_driving || m_camera.mode() != Camera::Mode::FirstPerson || m_camera.noclip) return false;
    return m_car.doorDistance(m_camera.position()) < 1.9f;
}

void Application::enterCar() {
    if (!m_car.bound() || m_driving) return;
    m_driving = true;
    m_showHelp = false;
    m_camera.setMode(Camera::Mode::Follow);
    m_car.resetCamera();                                  // chase camera from the car's current pose
    m_car.updateCamera(0.0f, m_in, m_camera, m_scene);   // this frame already renders the driving view
    m_renderer->cameraCut();
    m_car.setLights(m_villa.phase() != DayPhase::Day);
    audio::play(audio::Sfx::CarDoor);
    audio::play(audio::Sfx::EngineStart, 0.8f);
    if (m_carMusicResume) audio::carMusicPause(false);   // the stereo carries on where it stopped
    m_carMusicResume = false;
    toast("Driving: W/S throttle & brake/reverse, A/D steer, Space hand brake, C seat view, V bonnet camera, L lights, I interior lights, PgUp/PgDn seat height, R remote, Z back on the road after a crash, J wind, "
          "1-4 music, M music on/off, E get out");
}

void Application::exitCar() {
    if (!m_driving) return;
    if (!m_car.canExit()) { toast("Stop the car to get out"); return; }
    m_driving = false;
    m_carMusicResume = audio::carMusicPlaying();   // Phase 7: the stereo pauses with the engine
    audio::carMusicPause(true);
    glm::vec3 p = m_car.exitPoint();
    float ground = m_scene.groundHeight(p.x, p.z, p.y + 0.5f);
    glm::vec3 f = m_car.forward();
    m_camera.noclip = false;
    m_camera.setMode(Camera::Mode::FirstPerson);
    m_camera.setFov(62.0f);
    m_camera.setPose({p.x, ground + m_camera.eyeHeight, p.z}, glm::degrees(std::atan2(f.x, -f.z)) - 60.0f, -8.0f);
    m_renderer->cameraCut();
    audio::setEngine(false, 800.0f, 0.0f);
    audio::play(audio::Sfx::CarDoor);
    toast("Parked. E near the driver's door to drive again");
}

// ---------------------------------------------------------------------------------
// Phase 10.2: back on the road after a crash (Z while driving)
// ---------------------------------------------------------------------------------
// Every frame on the wheels on a road notes the place. On the mountain road that is the route
// sample, the lane and the direction of travel, so the car returns to the middle of its lane; on
// the estate's roads, the driveway and the plaza it is a trail of the car's own poses.
void Application::trackRoadSpot() {
    const VehicleState& v = m_car.vehicle();
    int grounded = 0, paved = 0;
    for (int i = 0; i < 4; ++i) { grounded += v.contact[i] ? 1 : 0; paved += v.paved[i] ? 1 : 0; }
    if (grounded < 3 || (v.rotation * glm::vec3(0, 1, 0)).y < 0.85f) return;
    const glm::vec3 p = v.position, nose = m_car.forward();
    const auto& r = villa::mountainRoute();
    size_t at = r.size();
    float best = 3.5f * 3.5f;   // half the paved width
    for (size_t i = 0; i < r.size(); ++i) {
        const float dx = r[i].x - p.x, dz = r[i].z - p.z, d = dx * dx + dz * dz;
        if (d < best && std::abs(r[i].y - p.y) < 1.0f) { best = d; at = i; }
    }
    if (at > 0 && at + 1 < r.size()) {
        const glm::vec2 t = glm::normalize(glm::vec2(r[at + 1].x - r[at - 1].x, r[at + 1].z - r[at - 1].z));
        const float along = glm::dot(glm::vec2(nose.x, nose.z), t);
        // the direction only changes while really driving the other way, not while spinning after a hit
        const bool elsewhere = !m_spot.known || !m_spot.route || std::abs(static_cast<int>(at) - static_cast<int>(m_spot.station)) > 60;
        if (elsewhere || (v.speed > 4.0f && std::abs(v.bodySlip) < 0.25f && std::abs(along) > 0.7f))
            m_spot.way = along >= 0.0f ? 1.0f : -1.0f;
        m_spot.side = (p.x - r[at].x) * t.y - (p.z - r[at].z) * t.x >= 0.0f ? 1.0f : -1.0f;
        m_spot.station = at;
        m_spot.known = m_spot.route = true;
        m_spot.trail.clear();
        return;
    }
    const bool plaza = !r.empty() && paved >= 3 && glm::distance(p, r.back()) < 34.0f;
    if ((!plaza && !villa::onEstateRoad(p.x, p.z)) || std::abs(v.bodySlip) > 0.35f) return;
    // never in the way of the gate or the garage door: they may have closed since
    if (p.x > 8.0f && p.x < 19.0f && (std::abs(p.z + 38.0f) < 3.2f || std::abs(p.z + 5.7f) < 3.2f)) return;
    auto& trail = m_spot.trail;
    const float moved = trail.empty() ? 1e9f : glm::distance(trail.back().pos, p);
    if (moved < 2.0f) return;
    if (moved > 25.0f) trail.clear();   // set down somewhere else
    if (trail.size() >= 40) trail.erase(trail.begin());
    trail.push_back({p, glm::degrees(std::atan2(nose.x, nose.z)), -glm::degrees(std::asin(std::clamp(nose.y, -1.0f, 1.0f)))});
    m_spot.route = false;
    m_spot.known = true;
}

void Application::backOnRoad() {
    if (!m_driving) return;
    const glm::vec3 from = m_car.position(), nose = m_car.forward();
    RoadSpot::Pose to{from, glm::degrees(std::atan2(nose.x, nose.z)), 0.0f};   // never on a road yet: upright where it is
    if (m_spot.known && m_spot.route) {
        const auto& r = villa::mountainRoute();
        const size_t i = std::clamp<size_t>(m_spot.station, 3, r.size() - 4);
        const glm::vec3 d = glm::normalize(r[i + 3] - r[i - 3]) * m_spot.way;
        const glm::vec2 t = glm::normalize(glm::vec2(d.x, d.z)), left = glm::vec2(t.y, -t.x) * m_spot.way;   // left of the route
        to.pos = r[i] + glm::vec3(left.x, 0.0f, left.y) * (1.75f * m_spot.side);
        to.yaw = glm::degrees(std::atan2(d.x, d.z));
        to.pitch = -glm::degrees(std::asin(std::clamp(d.y, -1.0f, 1.0f)));
    } else if (m_spot.known) {
        auto& trail = m_spot.trail;   // a few metres before the wall it hit
        while (trail.size() > 1 && glm::distance(trail.back().pos, from) < 5.0f) trail.pop_back();
        to = trail.back();
    }
    // Onto the surface under the four wheels, with its slope and bank: set down level on a banked
    // bend, the anti-roll bars throw the car into the air.
    glm::quat rot = glm::angleAxis(glm::radians(to.yaw), glm::vec3(0, 1, 0)) * glm::angleAxis(glm::radians(to.pitch), glm::vec3(1, 0, 0));
    const glm::vec3 ahead = rot * glm::vec3(0, 0, 1.45f), aside = rot * glm::vec3(0.83f, 0, 0);
    glm::vec3 w[4];   // front left, front right, rear left, rear right
    for (int i = 0; i < 4; ++i) {
        w[i] = to.pos + ahead * (i < 2 ? 1.0f : -1.0f) + aside * (i % 2 == 0 ? 1.0f : -1.0f);
        const glm::vec3 top = w[i] + glm::vec3(0.0f, 1.2f, 0.0f);
        const float f = m_physics.sweepSphere(top, top - glm::vec3(0.0f, 2.4f, 0.0f), 0.1f);
        if (f > 0.0f && f < 1.0f) w[i].y = top.y - 2.4f * f - 0.1f;
    }
    const glm::vec3 z = glm::normalize(w[0] + w[1] - w[2] - w[3]), y = glm::normalize(glm::cross(z, w[0] + w[2] - w[1] - w[3]));
    if (y.y > 0.9f) {   // on something flat enough to be a road
        rot = glm::quat_cast(glm::mat3(glm::cross(y, z), y, z));
        to.pos = (w[0] + w[1] + w[2] + w[3]) * 0.25f;
    }
    to.pos += y * 0.05f;
    m_car.recover(to.pos, rot);
    m_trailInit = false;                                   // the plants beside the road: no wake across the jump
    m_car.updateCamera(0.0f, m_in, m_camera, m_scene);
    m_renderer->cameraCut();
    audio::play(audio::Sfx::EngineStart, 0.6f);
    toast("Back on the road");
    LOG_INFO("car: back on the road at (%.1f, %.1f, %.1f), %.1f m from the crash", to.pos.x, to.pos.y, to.pos.z, glm::distance(from, to.pos));
}

void Application::remoteOpen() {
    // Which door the remote drives (refinement pass): the gate and the garage are 31 m apart,
    // so "the nearest one" picked the gate from most of the driveway, and in the car the gate
    // always won within 45 m. Now: the one in front of the view (within 50 deg of the camera's
    // heading, the nearer if both), so walking or driving towards the garage drives the garage
    // and sitting in the car facing the gate drives the gate; if neither is ahead, the nearer.
    glm::vec3 p = m_driving ? m_car.position() : m_camera.position();
    glm::vec3 f = m_camera.forward();
    glm::vec2 view = glm::length(glm::vec2(f.x, f.z)) > 1e-3f ? glm::normalize(glm::vec2(f.x, f.z)) : glm::vec2(0.0f, -1.0f);
    const char* nearest = nullptr; const char* faced = nullptr;
    float nearD = 60.0f, facedD = 60.0f;
    for (const char* k : {"gate", "garage"}) {
        Interactive* it = m_animator.find(k);
        if (!it) continue;
        glm::vec3 c = (it->pickBox.min + it->pickBox.max) * 0.5f;
        glm::vec2 to(c.x - p.x, c.z - p.z);
        float d = glm::length(to);
        if (d < nearD) { nearD = d; nearest = k; }
        if (d > 1e-3f && glm::dot(to / d, view) > std::cos(glm::radians(50.0f)) && d < facedD) { facedD = d; faced = k; }
    }
    const char* best = faced ? faced : nearest;
    LOG_INFO("remote (%s): %s (ahead: %s, nearest: %s %.1f m)", m_driving ? "driving" : "walking", best ? best : "none",
             faced ? faced : "none", nearest ? nearest : "none", nearD);
    if (!best) { toast("Remote: no gate or garage door in range"); return; }
    audio::play(audio::Sfx::Beep);
    toggleInteractive(best);
}

// Cinematic walkthrough: opens the doors on the path first (entrance, dining sliders,
// balcony slider) so the camera never passes through closed glass.
void Application::startTour() {
    if (m_driving) { toast("Get out of the car first (E)"); return; }
    for (const char* k : {"entrance", "diningW", "diningE", "masterSlider", "masterDoor"}) m_animator.set(k, true);
    m_scene.probesDirty = true;
    m_camera.startCinematic(m_villa.tourPath(), 5.0f, true);
}

// Leaves the tour where the camera is: walking on the floor below, or free fly if the
// camera is high above it (aerial part of the tour), so the view never drops.
void Application::stopTour(const char* message) {
    glm::vec3 p = m_camera.position();
    float ground = m_scene.groundHeight(p.x, p.z, p.y - m_camera.eyeHeight);
    m_camera.noclip = p.y - ground > 2.6f;
    m_camera.setMode(Camera::Mode::FirstPerson);
    toast(message);
}

void Application::onKey(unsigned char k) {
    RenderSettings& s = m_renderer->settings;
    auto onoff = [](bool b) { return b ? "on" : "off"; };
    if (m_wakeT >= 0.0f && k != 27) {   // Phase 7: waking up - these keys skip, the rest wait
        if (std::strchr(" \reEwWaAsSdD", k)) m_wakeSkip = true;
        return;
    }
    if (m_sh.phase() == SilentHillEvent::Phase::PreRoll || m_sh.cinematic()) {   // Phase 9.1: Enter / Esc skip, the rest wait
        if (k == '\r' || k == 27) m_sh.skip();
        return;
    }
    if (k == 'y') { replaySilentHill(); return; }   // Phase 9.1: see the arrival at the town sign (again)
    if (m_driving) {   // while driving these keys belong to the car
        switch (k) {
            // Phase 8: no camera cut - the view glides between the chase camera and the seat
            case 'c': m_car.toggleView(); toast(m_car.cockpit() ? "Driver's seat view" : "Chase camera"); return;
            case 'v': m_car.toggleHood(); toast(m_car.hood() ? "Bonnet camera" : "Chase camera"); return;   // Phase 8
            case 'l': m_car.setLights(!m_car.lightsOn()); toast(std::string("Headlights: ") + onoff(m_car.lightsOn())); return;
            case 'i': toast(std::string("Interior lights: ") + m_car.cycleCabinLights()); return;   // Phase 8
            case 'r': remoteOpen(); return;
            case 'z': backOnRoad(); return;   // Phase 10.2 (P is the pool lights)
            // Phase 7: the car stereo (keys 1-4 pick a track, M plays / pauses)
            case '1': case '2': case '3': case '4': carMusicKey(k - '1'); return;
            case 'm':
                if (audio::musicTrackCount() == 0) { toast(noMusicReason()); return; }
                audio::carMusicToggle();
                m_shStereo = false;   // Phase 9.1: the driver chose
                toast(std::string("Music: ") + (audio::carMusicPlaying() ? "playing " + audio::musicTrackTitle(audio::carMusicTrack()) : "paused"));
                return;
            case 'b': m_motionBlurOn = !m_motionBlurOn; toast(std::string("Motion blur: ") + onoff(m_motionBlurOn)); return;   // Phase 10
            case 'n': case '\t': case '5': case '6': return;
            default: break;
        }
    }
    switch (k) {
        case 27:
            if (m_mouseCaptured) { m_mouseCaptured = false; glutSetCursor(GLUT_CURSOR_INHERIT); }
            else glutLeaveMainLoop();
            break;
        case 'h': m_showHelp = !m_showHelp; break;
        case 'u': m_showPanel = !m_showPanel; m_panelSel = 0; break;
        case '\r':
            if (m_showPanel) {
                std::vector<int> rows;
                panelRows(rows);
                if (!rows.empty()) toggleInteractive(m_animator.items()[rows[std::clamp(m_panelSel, 0, (int)rows.size() - 1)]].key);
            }
            break;
        case 'e':
            if (m_driving) exitCar();
            else if (m_hover >= 0) interact();
            else if (nearCar()) enterCar();
            break;
        case '1': toggleInteractive("entrance"); break;
        case '2': toggleInteractive("diningW"); break;
        case '3': toggleInteractive("curtainL"); break;
        case '4': toggleInteractive("garage"); break;
        case '5': toggleInteractive("masterSlider"); break;
        case '6': toggleInteractive("masterDoor"); break;
        case 't': toggleInteractive("tv"); break;
        case 'j':   // Phase 8.3: wind on / off - trees, plants and the lawn ease to rest or back into the wind
            s.wind = !s.wind;
            toast(s.wind ? "Wind: on (trees and plants sway)" : "Wind: off (the vegetation settles)");
            break;
        case 'q':   // Phase 7: rain on / off (eases in and out)
            m_rainTarget = m_rainTarget > 0.5f ? 0.0f : 1.0f;
            m_duskRain = false;   // the rain is the player's now
            toast(m_rainTarget > 0.5f ? "Rain: starting" : "Rain: stopping");
            m_scene.probesDirty = true;
            break;
        case 'l': {   // all room circuits together (the panel and wall switches control rooms one by one)
            bool on = false;
            for (int g : m_villa.interiorGroups) on |= m_scene.groups[g].on;
            m_villa.setInterior(m_scene, !on);
            toast(std::string("All interior lights: ") + onoff(!on));
            break;
        }
        case 'o': m_scene.toggleGroup(m_villa.groupExterior); toast(std::string("Exterior lights: ") + onoff(m_scene.groups[m_villa.groupExterior].on)); break;
        case 'p': m_scene.toggleGroup(m_villa.groupPool); toast(std::string("Pool lights: ") + onoff(m_scene.groups[m_villa.groupPool].on)); break;
        case 'f': m_scene.toggleGroup(m_villa.groupFireplace); toast(std::string("Fireplace: ") + onoff(m_scene.groups[m_villa.groupFireplace].on)); break;
        case 'k': {
            DayPhase next = static_cast<DayPhase>((static_cast<int>(m_villa.phase()) + 1) % static_cast<int>(DayPhase::Count));
            m_villa.setPhase(m_scene, next, 4.0f);
            toast(std::string("Time of day: ") + dayPhaseName(next));
            // Phase 10: the rainy dusk brings the rain with it, and takes it away again
            if (next == DayPhase::RainyDusk && m_rainTarget < 0.5f) { m_rainTarget = 1.0f; m_duskRain = true; m_scene.probesDirty = true; }
            else if (next != DayPhase::RainyDusk && m_duskRain) { m_rainTarget = 0.0f; m_duskRain = false; m_scene.probesDirty = true; }
            break;
        }
        case '\t':
            m_camera.setMode(m_camera.mode() == Camera::Mode::Orbit ? Camera::Mode::FirstPerson : Camera::Mode::Orbit);
            toast(std::string("Camera: ") + m_camera.modeName());
            break;
        case 'n':
            m_camera.noclip = !m_camera.noclip;
            if (!m_camera.noclip) m_camera.setPose(m_camera.position(), m_camera.yawDeg(), m_camera.pitchDeg());   // land where we are
            toast(std::string("Free fly (no collision): ") + onoff(m_camera.noclip));
            break;
        case 'm':
            m_mouseCaptured = !m_mouseCaptured;
            glutSetCursor(m_mouseCaptured ? GLUT_CURSOR_NONE : GLUT_CURSOR_INHERIT);
            if (m_mouseCaptured) glutWarpPointer(m_winW / 2, m_winH / 2);
            break;
        case 'v': {
            m_bookmark = (m_bookmark + 1) % static_cast<int>(m_scene.bookmarks.size());
            const CameraBookmark& b = m_scene.bookmarks[m_bookmark];
            // high viewpoints (aerial) switch to free fly, so walking does not drop the camera
            float ground = m_scene.groundHeight(b.position.x, b.position.z, b.position.y - m_camera.eyeHeight);
            m_camera.noclip = b.position.y - ground > 2.6f;
            m_camera.flyTo(b);
            toast("View: " + b.name);
            break;
        }
        case 'b':
            if (m_camera.cinematicActive()) stopTour("Cinematic tour: off");
            else { startTour(); toast("Cinematic walkthrough: on (B, WASD or mouse to take over)"); }
            break;
        case '`':   // developer mode: debug visualisations (never active by accident)
            m_developerMode = !m_developerMode;
            if (!m_developerMode) s.debugView = DebugView::None;
            toast(std::string("Developer mode: ") + onoff(m_developerMode));
            break;
        case 'g':
            if (!m_developerMode) { toast("Debug views need developer mode (` key)"); break; }
            s.debugView = static_cast<DebugView>((static_cast<int>(s.debugView) + 1) % static_cast<int>(DebugView::Count));
            toast(std::string("Debug view: ") + debugViewName(s.debugView));
            break;
        case 'x': s.autoExposure = !s.autoExposure; if (!s.autoExposure) s.manualExposure = m_renderer->currentExposure(); toast(std::string("Auto exposure: ") + onoff(s.autoExposure)); break;
        case '=': case '+': s.exposureEV += 0.25f; toast("Exposure compensation " + std::to_string(s.exposureEV).substr(0, 5) + " EV"); break;
        case '-': s.exposureEV -= 0.25f; toast("Exposure compensation " + std::to_string(s.exposureEV).substr(0, 5) + " EV"); break;
        case 'r':
            if (!m_developerMode) { remoteOpen(); break; }   // gate / garage remote
            toast(m_renderer->reloadShaders() ? "Shaders reloaded" : "Shader reload FAILED (see console)");
            m_scene.probesDirty = true;
            break;
        default: break;
    }
}

void Application::seatToast(int step) {
    toast("Seat height: " + std::to_string(step) + " / " + std::to_string(CarController::seatSteps()) +
          (m_car.cockpit() ? "" : "  (C: driver's seat view)"));
}

void Application::onSpecial(int k) {
    RenderSettings& s = m_renderer->settings;
    auto onoff = [](bool b) { return b ? "on" : "off"; };
    if (m_wakeT >= 0.0f) {   // Phase 7: arrows skip the wake-up; F11 still leaves fullscreen
        if (k == GLUT_KEY_LEFT || k == GLUT_KEY_RIGHT || k == GLUT_KEY_UP || k == GLUT_KEY_DOWN) m_wakeSkip = true;
        if (k != GLUT_KEY_F11) return;
    }
    if ((m_sh.phase() == SilentHillEvent::Phase::PreRoll || m_sh.cinematic()) && k != GLUT_KEY_F11 && k != GLUT_KEY_F12) return;   // Phase 9.1
    if (m_driving && (k == GLUT_KEY_PAGE_UP || k == GLUT_KEY_PAGE_DOWN)) {   // Phase 8: seat height
        seatToast(m_car.adjustSeat(k == GLUT_KEY_PAGE_UP ? 1 : -1));
        return;
    }
    switch (k) {
        case GLUT_KEY_F1: m_showHelp = !m_showHelp; break;
        case GLUT_KEY_UP: if (m_showPanel) m_panelSel = std::max(0, m_panelSel - 1); break;
        case GLUT_KEY_DOWN: if (m_showPanel) ++m_panelSel; break;
        case GLUT_KEY_F2: m_showStats = !m_showStats; break;
        case GLUT_KEY_F3: s.shadows = !s.shadows; m_scene.probesDirty = true; toast(std::string("Shadows: ") + onoff(s.shadows)); break;
        case GLUT_KEY_F4: s.ssao = !s.ssao; toast(std::string("SSAO: ") + onoff(s.ssao)); break;
        case GLUT_KEY_F5: s.ibl = !s.ibl; toast(std::string("Image-based lighting: ") + onoff(s.ibl)); break;
        case GLUT_KEY_F6: s.probes = !s.probes; toast(std::string("Interior light probes: ") + onoff(s.probes)); break;
        case GLUT_KEY_F7: s.bloom = !s.bloom; toast(std::string("Bloom: ") + onoff(s.bloom)); break;
        case GLUT_KEY_F8: s.normalMaps = !s.normalMaps; m_scene.probesDirty = true; toast(std::string("Normal maps: ") + onoff(s.normalMaps)); break;
        case GLUT_KEY_F9:
            s.toneMapper = static_cast<ToneMapper>((static_cast<int>(s.toneMapper) + 1) % 4);
            toast(std::string("Tone mapping: ") + toneMapperName(s.toneMapper));
            break;
        case GLUT_KEY_F10: s.msaa = !s.msaa; toast(std::string("MSAA 4x: ") + onoff(s.msaa)); break;
        case GLUT_KEY_F11: glutFullScreenToggle(); break;
        case GLUT_KEY_F12: {
            std::time_t t = std::time(nullptr);
            char name[64];
            std::strftime(name, sizeof(name), "shot_%Y%m%d_%H%M%S.png", std::localtime(&t));
            m_renderer->saveScreenshot(paths::output("screenshots") + name);
            toast(std::string("Screenshot saved: screenshots/") + name);
            glm::vec3 p = m_camera.position(), f = m_camera.forward();
            LOG_INFO("camera %s at (%.2f, %.2f, %.2f) looking (%.2f, %.2f, %.2f)", m_camera.modeName(), p.x, p.y, p.z, f.x, f.y, f.z);
            break;
        }
        default: break;
    }
}

// ---------------------------------------------------------------------------------
// Frame
// ---------------------------------------------------------------------------------
void Application::update(float dt) {
    if (m_opt.capture && m_testDrag != glm::vec2(0.0f)) {   // --cockpittest: a held left-button drag, per frame
        m_in.mouseDown[0] = true;
        m_in.mouseDelta += m_testDrag;
    }
    m_in.shift = m_in.specialDown[GLUT_KEY_SHIFT_L] || m_in.specialDown[GLUT_KEY_SHIFT_R];
    m_in.ctrl = m_in.specialDown[GLUT_KEY_CTRL_L] || m_in.specialDown[GLUT_KEY_CTRL_R];
    m_in.alt = m_in.specialDown[GLUT_KEY_ALT_L] || m_in.specialDown[GLUT_KEY_ALT_R];

    // Manual input always wins: moving or looking during the cinematic tour hands control back.
    if (m_camera.cinematicActive() && m_opt.recordDir.empty() && m_opt.benchmarkSeconds <= 0.0 && !m_opt.capture) {
        bool move = false;
        for (char c : {'w', 'a', 's', 'd', ' ', 'c'}) move |= m_in.key(c);
        for (int k : {GLUT_KEY_LEFT, GLUT_KEY_RIGHT, GLUT_KEY_UP, GLUT_KEY_DOWN}) move |= m_in.specialDown[k];
        if (move || glm::dot(m_in.mouseDelta, m_in.mouseDelta) > 4.0f) stopTour("Cinematic tour stopped: manual control");
    }
    updateWake(dt);
    Input camIn = m_in;
    if (m_showPanel)   // arrows navigate the panel
        for (int k : {GLUT_KEY_UP, GLUT_KEY_DOWN}) camIn.specialDown[k] = false;
    if (!m_driving && m_wakeT < 0.0f) m_camera.update(camIn, dt, m_scene);
    m_animator.update(dt, m_scene);
    m_renderer->effects.clear();
    if (m_physics.ready()) {
        // a door or gate that would sweep into the car stops (opening) or reopens (closing)
        for (int i : m_physics.syncKinematic(m_animator, dt)) {
            const std::string& name = m_animator.items()[i].name;
            toast(name + (m_animator.obstructed(i) ? ": obstruction - reopening" : ": stopped - the car is in the way"));
            LOG_INFO("obstruction: %s blocked by the car", name.c_str());
            ++m_obstructions;
        }
        updateSilentHill(dt);
        static const Input none;   // Phase 9.1: during the sequence the player's hands are off the wheel
        const bool hold = m_sh.cinematic() || m_sh.phase() == SilentHillEvent::Phase::PreRoll;
        m_car.control(dt, hold ? none : m_in, m_driving);
        m_physics.step(dt);
        m_car.pose(m_scene, m_driving, dt);   // interpolated between the last two physics steps
        if (m_driving) trackRoadSpot();
        if (m_driving && m_car.cockpit() && m_in.wheel != 0.0f)   // Phase 8: the wheel sets the seat height
            seatToast(m_car.adjustSeat(m_in.wheel > 0.0f ? 1 : -1));
        if (m_driving) m_car.updateCamera(dt, hold ? none : m_in, m_camera, m_scene);
        if (m_driving) viewSilentHill();
        m_sh.appendFogLights(m_renderer->effects, m_car.bodyMatrix(), m_camera.position(), m_car.lightsOn(), m_driving ? m_car.brake() : 0.0f);
        // Phase 8.4: tyre smoke, skid marks, sparks and exhaust flames
        m_car.appendEffects(m_renderer->effects);
    }
    {   // Phase 8: in the driver's seat the exposure is metered for the road (eases with the glide)
        float seat = m_driving ? m_car.seatWeight() : 0.0f;
        // ... in daylight only: after dark the cabin is lit by its own lamps and must not be darkened
        float day = std::clamp((std::log2(std::max(m_scene.environment.skyIntensity, 1e-4f)) + 5.0f) / 5.0f, 0.0f, 1.0f);
        m_renderer->viewExposureEV = -0.8f * seat * day;
    }
    syncSwitches();
    m_villa.update(m_scene, dt);
    m_scene.update(dt);
    // grass benders (Phase 6): the walker's feet and the car's two axles push blades aside
    {
        glm::vec4* b = m_scene.grass.benders;
        const bool walking = !m_driving && m_camera.mode() == Camera::Mode::FirstPerson && !m_camera.noclip;
        glm::vec3 feet = m_camera.position() - glm::vec3(0.0f, m_camera.eyeHeight, 0.0f);
        b[0] = walking ? glm::vec4(feet, 0.55f) : glm::vec4(0.0f);
        updateLeaves(static_cast<float>(dt));
        if (m_car.bound()) {
            glm::vec3 p = m_car.position(), f = m_car.forward();
            b[1] = glm::vec4(p + f * 1.45f, 1.05f);
            b[2] = glm::vec4(p - f * 1.45f, 1.05f);
        }
        // Phase 9: feet and vehicle for the forest's plants. The path of the last 1.8 s is kept in
        // nodes; each pushes the plants beside it with a strength that swings back to rest.
        VegetationWake& w = m_scene.wake;
        w.feet = b[0];
        if (m_car.bound()) {
            const glm::vec3 p = m_car.position(), v = m_trailInit && dt > 1e-4 ? (p - m_trailLast) / static_cast<float>(dt) : glm::vec3(0.0f);
            const float speed = std::min(glm::length(v), 60.0f);
            if (!m_trailInit || glm::distance(p, m_trailLast) > 8.0f) {
                for (TrailNode& n : m_trail) n = {p, 0.0f, 10.0f};
                m_trailInit = true;
            }
            m_trailLast = p;
            for (TrailNode& n : m_trail) n.age += static_cast<float>(dt);
            m_trail[0] = {p, speed, 0.0f};                          // the head follows the car
            if (m_trail[1].age > 0.28f) {                           // a new node every 0.28 s
                for (int i = VegetationWake::N - 1; i > 1; --i) m_trail[i] = m_trail[i - 1];
                m_trail[1] = m_trail[0];
            }
            for (int i = 0; i < VegetationWake::N; ++i) {
                const TrailNode& n = m_trail[i];
                const float s = std::min(n.speed / 16.0f, 1.3f) * std::exp(-n.age * 1.9f) * std::cos(n.age * 4.2f);
                w.node[i] = glm::vec4(n.pos, i == VegetationWake::N - 1 ? 0.0f : s);
            }
            glm::vec3 d = speed > 0.5f ? v / glm::length(v) * std::min(speed / 14.0f, 2.2f) : glm::vec3(0.0f);
            m_draft += (d - m_draft) * (1.0f - std::exp(-static_cast<float>(dt) * 4.0f));
            w.draft = glm::vec4(m_draft, 0.0f);
        }
    }

    // what interactive object is the camera looking at? (ray from the eye, 3.5 m reach,
    // blocked by walls and closed doors in between)
    updateMusic();
    updateWeather(dt);
    m_hover = m_camera.mode() == Camera::Mode::FirstPerson && !m_driving && m_wakeT < 0.0f
                  ? m_animator.pick(m_camera.position(), m_camera.forward(), 3.5f, &m_scene.colliders) : -1;
    m_in.endFrame();
}

void Application::frame() {
    if (!m_running) return;
    const auto cpuStart = std::chrono::steady_clock::now();   // CPU frame time: frame start to the swap
    if (!m_opt.offscreen) {   // the image always matches the window (fullscreen toggles, missed resize events)
        int w = glutGet(GLUT_WINDOW_WIDTH), h = glutGet(GLUT_WINDOW_HEIGHT);
        if (w > 0 && h > 0 && (w != m_renderer->width() || h != m_renderer->height())) {
            m_winW = w;
            m_winH = h;
            m_renderer->resize(w, h);
        }
    }
    double dt = m_clock.tick();
    dt = std::min(dt, 0.1);   // avoid huge steps after a stall (window drag, breakpoint)
    if (m_opt.capture || m_opt.benchmarkSeconds > 0.0) dt = m_opt.capture ? 1.0 / 60.0 : dt;
    if (m_opt.edgeTest) dt = 1.0 / 60.0;            // edge test: one physics step per frame
    if (m_opt.launchTest) {                         // launch test: the uneven frame times of a real session (~75 fps)
        static const double ms[] = {13.1, 12.4, 15.8, 11.9, 13.6, 17.2, 12.2, 13.0, 14.7, 11.6, 13.3, 12.8, 19.5};
        static int i = 0;
        dt = ms[i++ % 13] * 1e-3;
    }
    if (m_opt.garageTest) dt = 1.0 / 90.0;          // garage test: a 90 Hz display against 60 Hz physics (exposes judder)
    if (!m_opt.recordDir.empty()) dt = 1.0 / 30.0;   // offline video: fixed 30 fps time step
    if (m_opt.cinematicRun()) dt = 1.0 / 60.0;       // Phase 9.1: its film has 60 fps
    m_time += dt;
    if (m_opt.cinematicRun()) stepCinematicRun(dt);
    else if (!m_opt.recordDir.empty()) stepRecording();

    if (m_opt.benchmarkSeconds > 0.0) stepBenchmark(dt);
    if (m_opt.garageTest) stepGarage(dt);
    if (m_opt.launchTest) stepLaunch();
    else if (m_opt.edgeTest) stepEdge(dt);
    {
        const auto u0 = std::chrono::steady_clock::now();
        update(static_cast<float>(dt));
        static double acc = 0; static int nf = 0;
        acc += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - u0).count();
        if (std::getenv("SV_CPU_PROFILE") && ++nf == 300) { LOG_INFO("cpu profile: update %.2f ms/frame", acc / nf); acc = 0; nf = 0; }
    }

    // The seat and bonnet glide smoothly. Drop old camera history at the
    // start of either glide without snapping the exposure to the new view.
    const int view = !m_driving ? 0 : m_car.cockpit() ? 2 : m_car.hood() ? 3 : 1;
    if (view != m_lastView) m_renderer->invalidateHistory();
    m_lastView = view;
    m_renderer->render(m_scene, m_camera, static_cast<float>(dt), static_cast<float>(m_time));
    if (m_recordFrame >= 0 && !m_opt.cinematicRun()) {
        char name[32];
        std::snprintf(name, sizeof(name), "f%05d.jpg", m_recordFrame++);
        m_renderer->saveScreenshot(m_opt.recordDir + "/" + name);
        {   // Phase 6 hotfix: the full telemetry (gear, camera, slip, surface)
            audio::EngineControl c = m_car.audioControl();
            c.on = m_driving; c.rpm = m_car.rpm(); c.throttle = m_driving ? m_car.throttle() : 0.0f; c.speed = m_car.speed();
            m_engineTrack.push_back(c);
        }
    }
    {
        GpuScope s(m_renderer->gpuProfiler(), "Overlay");
        m_renderer->beginOverlay();
        if (!m_opt.capture || m_captureOverlay) drawOverlay();
    }
    if (m_recordFrame >= 0 && m_opt.cinematicRun() && m_opt.recordEvery > 1 && m_recordFrame % m_opt.recordEvery) { audio::renderOffline(++m_recordFrame * dt); }
    else if (m_recordFrame >= 0 && m_opt.cinematicRun()) {   // Phase 9.1: the picture as the player sees it, letterbox and HUD included
        char name[32];
        std::snprintf(name, sizeof(name), "f%05d.jpg", m_recordFrame++);
        m_renderer->saveScreenshot(m_opt.recordDir + "/" + name);
        audio::renderOffline(m_recordFrame * dt);
    }
    if (m_opt.capture) stepCapture();
    m_renderer->present();
    if (m_opt.benchmarkSeconds > 0.0 && m_benchTime > 3.0)
        m_benchCpuMs.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - cpuStart).count());
    glutSwapBuffers();

    // stats
    m_fpsAccum += dt;
    m_fpsFrames++;
    if (m_fpsAccum >= 0.5) {
        m_shownFps = m_fpsFrames / m_fpsAccum;
        m_shownMs = 1000.0 * m_fpsAccum / m_fpsFrames;
        m_fpsAccum = 0.0;
        m_fpsFrames = 0;
    }
    m_sysTimer += dt;
    if (m_sysTimer > 1.0) { m_sysSnap = m_sys.sample(); m_sysTimer = 0.0; }
    if (m_firstFrame) {
        m_firstFrame = false;
        checkGLErrors("first frame");
    }
}

// ---------------------------------------------------------------------------------
// Smart Home panel (U): every controllable item, grouped by room. Arrows + Enter, or click.
// ---------------------------------------------------------------------------------
static const char* const kRoomOrder[] = {"Entrance hall", "Living room", "Kitchen", "Dining", "Garage", "Gallery & corridor",
                                         "Master bedroom", "Master bath", "Bedroom 2", "Bath 2", "Rooftop", "Garden & pool",
                                         "Estate"};

void Application::panelRows(std::vector<int>& rows) const {
    rows.clear();
    auto& items = const_cast<Animator&>(m_animator).items();
    for (const char* room : kRoomOrder)
        for (size_t i = 0; i < items.size(); ++i) {
            const Interactive& it = items[i];
            if (it.room != room) continue;
            bool dup = false;   // a pair is one row (both curtains)
            if (!it.pair.empty())
                for (int r : rows) dup |= items[r].pair == it.pair;
            if (!dup) rows.push_back(static_cast<int>(i));
        }
}

void Application::drawPanel(TextOverlay& o) {
    std::vector<int> rows;
    panelRows(rows);
    m_panelHits.clear();
    if (rows.empty()) return;
    m_panelSel = std::clamp(m_panelSel, 0, static_cast<int>(rows.size()) - 1);
    const float W = static_cast<float>(m_renderer->width()), Hh = static_cast<float>(m_renderer->height());
    const float lh = o.lineHeight(), pad = lh * 0.5f, rowH = lh * 0.86f;
    const glm::vec4 accent(0.95f, 0.78f, 0.45f, 1.0f), text(0.93f, 0.92f, 0.90f, 1.0f), dim(0.62f, 0.78f, 0.92f, 1.0f);
    auto& items = m_animator.items();
    // two columns when it does not fit the height
    std::vector<std::pair<std::string, int>> lines;   // header (item -1) or item row
    std::string room;
    for (int r : rows) {
        if (items[r].room != room) { room = items[r].room; lines.push_back({room, -1}); }
        lines.push_back({"", r});
    }
    float nameW = 0;
    for (int r : rows) nameW = std::max(nameW, o.measure(items[r].pair.empty() || items[r].lightGroup >= 0 ? items[r].name : items[r].name));
    const float stateW = o.measure("Closing  "), colW = nameW + stateW + pad * 3;
    const int perCol = std::max(8, static_cast<int>((Hh - lh * 4) / rowH));
    const int cols = (static_cast<int>(lines.size()) + perCol - 1) / perCol;
    const float w = cols * colW + pad * 2, h = std::min<float>(static_cast<float>(perCol), static_cast<float>(lines.size())) * rowH + lh * 2.2f;
    const float x0 = W - w - pad * 2, y0 = pad * 2;
    o.rect(x0, y0, w, h, glm::vec4(0.015f, 0.015f, 0.02f, 0.8f));
    o.text(x0 + pad, y0 + pad * 0.6f, "SMART HOME      U closes   arrows + Enter or click", accent);
    for (size_t i = 0; i < lines.size(); ++i) {
        int col = static_cast<int>(i) / perCol, row = static_cast<int>(i) % perCol;
        float x = x0 + pad + col * colW, y = y0 + lh * 1.6f + row * rowH;
        if (lines[i].second < 0) { o.text(x, y, lines[i].first, dim); continue; }
        const Interactive& it = items[lines[i].second];
        bool sel = rows[m_panelSel] == lines[i].second;
        if (sel) o.rect(x - pad * 0.4f, y - rowH * 0.08f, colW - pad * 0.6f, rowH, glm::vec4(0.95f, 0.78f, 0.45f, 0.18f));
        o.text(x + pad * 0.6f, y, it.name, text);
        const char* st = it.lightGroup >= 0 || it.verbOn != "Open" ? (it.open() ? "On" : "Off")
                                                                  : it.moving() ? (it.open() ? "Opening" : "Closing") : (it.open() ? "Open" : "Closed");
        bool on = it.open();
        o.text(x + pad * 0.6f + nameW + pad, y, st, on ? accent : glm::vec4(0.6f, 0.6f, 0.6f, 1.0f));
        m_panelHits.push_back({y, y + rowH, x, x + colW, lines[i].second});
    }
}

bool Application::panelClick(int x, int y) {
    for (const PanelHit& h : m_panelHits)
        if (y >= h.y0 && y < h.y1 && x >= h.x0 && x < h.x1) {
            toggleInteractive(m_animator.items()[h.item].key);
            std::vector<int> rows;
            panelRows(rows);
            for (size_t i = 0; i < rows.size(); ++i)
                if (rows[i] == h.item) m_panelSel = static_cast<int>(i);
            return true;
        }
    return false;
}

void Application::drawOverlay() {
    TextOverlay& o = *m_overlay;
    const float W = static_cast<float>(m_renderer->width()), Hh = static_cast<float>(m_renderer->height());
    const float lh = o.lineHeight(), pad = lh * 0.6f;
    const glm::vec4 panel(0.02f, 0.02f, 0.025f, 0.55f), text(0.93f, 0.92f, 0.90f, 1.0f), dim(0.75f, 0.74f, 0.72f, 0.75f);
    const glm::vec4 accent(0.95f, 0.78f, 0.45f, 1.0f);
    o.begin(static_cast<int>(W), static_cast<int>(Hh));
    if (m_wakeT >= 0.0f) {   // Phase 7: waking up - only the eyelids
        drawWake(o, W, Hh);
        o.end();
        return;
    }
    const auto dip = [&] { if (m_sh.black() > 0.0f) o.rect(0.0f, 0.0f, W, Hh, glm::vec4(0.0f, 0.0f, 0.0f, m_sh.black())); };
    if (m_sh.cinematic()) {   // Phase 9.1: 2.39:1 bars, no HUD, a quiet hint for the first seconds
        const float bar = 0.5f * std::max(Hh - W / 2.39f, Hh * 0.06f) * m_sh.letterbox();
        o.rect(0.0f, 0.0f, W, bar, glm::vec4(0.0f, 0.0f, 0.0f, 1.0f));
        o.rect(0.0f, Hh - bar, W, bar, glm::vec4(0.0f, 0.0f, 0.0f, 1.0f));
        const float t = m_sh.time(), a = std::clamp((t - 2.6f) / 0.8f, 0.0f, 1.0f) * std::clamp((8.0f - t) / 1.5f, 0.0f, 1.0f);
        const std::string msg = "Enter  skip";
        if (a > 0.0f) o.text(W - o.measure(msg) - pad * 2, Hh - bar * 0.5f - lh * 0.5f, msg, glm::vec4(0.75f, 0.76f, 0.78f, 0.5f * a));
        dip();
        o.end();
        return;
    }

    // minimal hint, bottom-left
    if (!m_showHelp) o.text(pad, Hh - lh - pad, std::string("H  controls      ") + m_camera.modeName(), dim);

    // A debug visualisation is never mistaken for the final image: it is always labelled.
    if (m_renderer->settings.debugView != DebugView::None) {
        std::string msg = std::string("DEBUG VIEW: ") + debugViewName(m_renderer->settings.debugView) + "   (G next, ` exit developer mode)";
        float w = o.measure(msg) + 2 * pad;
        o.rect(pad, pad, w, lh + pad, glm::vec4(0.55f, 0.08f, 0.04f, 0.85f));
        o.text(pad * 2, pad * 1.5f, msg, glm::vec4(1.0f, 0.92f, 0.85f, 1.0f));
    }

    // crosshair while mouse-look is captured
    if (m_mouseCaptured) o.rect(W * 0.5f - 2, Hh * 0.5f - 2, 4, 4, glm::vec4(1, 1, 1, 0.6f));

    // interaction prompt
    if (m_hover >= 0) {
        const Interactive& it = m_animator.items()[m_hover];
        std::string msg = "[E]  " + (it.open() ? it.verbOff : it.verbOn) + " " + it.name;
        float w = o.measure(msg) + 2 * pad;
        o.rect((W - w) * 0.5f, Hh * 0.78f, w, lh + pad, panel);
        o.text((W - w) * 0.5f + pad, Hh * 0.78f + pad * 0.5f, msg, text);
    }

    if (m_hover < 0 && nearCar()) {
        std::string msg = "[E]  Get in  Mercedes-AMG GT 63";
        float w = o.measure(msg) + 2 * pad;
        o.rect((W - w) * 0.5f, Hh * 0.78f, w, lh + pad, panel);
        o.text((W - w) * 0.5f + pad, Hh * 0.78f + pad * 0.5f, msg, text);
    }
    if (m_driving) {   // compact dashboard, bottom centre
        // Phase 8: in the driver's seat the car's own instruments show this, so the text
        // read-out is left out there (it fades back in on the way out to the chase camera)
        const float hudAlpha = 1.0f - m_car.seatWeight();
        if (hudAlpha > 0.01f) {
            char b[128];
            int gear = m_car.gear();
            std::snprintf(b, sizeof(b), "%3.0f km/h   %s   %4.0f rpm   %s", std::abs(m_car.speedKmh()),
                          gear < 0 ? "R" : gear == 0 ? "N" : ("D" + std::to_string(gear)).c_str(), m_car.rpm(), m_car.lightsOn() ? "lights" : "");
            float w = o.measure(b) + 2 * pad;
            o.rect((W - w) * 0.5f, Hh - lh * 2.4f, w, lh + pad, glm::vec4(panel.r, panel.g, panel.b, panel.a * hudAlpha));
            o.text((W - w) * 0.5f + pad, Hh - lh * 2.4f + pad * 0.5f, b, glm::vec4(text.r, text.g, text.b, hudAlpha));
        }
        // Phase 8.4: nitro gauge (all views): a slim bar at the bottom right, blue while it
        // fires, dim and blinking while an emptied tank refills to its 25 % restart
        {
            const float bw = std::max(140.0f, W * 0.11f), bh = std::max(6.0f, lh * 0.32f);
            const float bx = W - bw - pad * 3.0f, by = Hh - lh * 1.6f;
            const float tank = m_car.nitroTank();
            const bool on = m_car.nitroOn(), locked = m_car.nitroLocked();
            const float blink = locked ? 0.45f + 0.35f * static_cast<float>(std::sin(m_time * 8.0) > 0.0) : 1.0f;
            o.text(bx, by - lh * 1.05f, "NITRO  [Shift]", glm::vec4(dim.r, dim.g, dim.b, 0.85f));
            o.rect(bx - 2.0f, by - 2.0f, bw + 4.0f, bh + 4.0f, glm::vec4(panel.r, panel.g, panel.b, panel.a));
            glm::vec4 fill = on ? glm::vec4(0.45f, 0.75f, 1.0f, 1.0f) : glm::vec4(0.25f, 0.52f, 0.95f, 0.85f * blink);
            o.rect(bx, by, bw * tank, bh, fill);
            if (m_car.driftDeg() != 0.0f && std::abs(m_car.speedKmh()) > 20.0f) {
                o.text(bx, by - lh * 2.2f, "DRIFT  " + std::to_string(static_cast<int>(std::abs(m_car.driftDeg()))) + " deg",
                       glm::vec4(1.0f, 0.78f, 0.35f, 0.95f));
            }
        }
        // Phase 7: the stereo, one quiet line above the dashboard
        const int tr = audio::carMusicTrack();
        if (tr >= 0) {
            const bool playing = audio::carMusicPlaying();
            const int sec = static_cast<int>(audio::carMusicPosition());
            char m[256];
            std::snprintf(m, sizeof(m), "%s  %d  %s   %d:%02d", playing ? ">" : "||", tr + 1, audio::musicTrackTitle(tr).c_str(), sec / 60, sec % 60);
            float mw = o.measure(m) + 2 * pad;
            o.rect((W - mw) * 0.5f, Hh - lh * 3.75f, mw, lh + pad * 0.6f, glm::vec4(panel.r, panel.g, panel.b, panel.a * 0.7f));
            o.text((W - mw) * 0.5f + pad, Hh - lh * 3.75f + pad * 0.3f, m, playing ? dim : glm::vec4(dim.r, dim.g, dim.b, 0.5f));
        }
    }
    if (m_showPanel) drawPanel(o);

    // toast (fades out)
    double age = m_time - m_toastTime;
    if (age < 2.5 && !m_toast.empty()) {
        float a = static_cast<float>(std::clamp(2.5 - age, 0.0, 1.0));
        float w = o.measure(m_toast) + 2 * pad;
        o.rect((W - w) * 0.5f, pad * 2, w, lh + pad, glm::vec4(panel.r, panel.g, panel.b, panel.a * a));
        o.text((W - w) * 0.5f + pad, pad * 2 + pad * 0.5f, m_toast, glm::vec4(text.r, text.g, text.b, a));
    }

    if (m_showHelp) {
        // Controls panel: two columns of grouped bindings. Keys are listed by their Latin
        // label; they work on any keyboard layout (see Win32Keyboard).
        struct Row { const char* key; const char* what; };
        struct Group { const char* title; std::vector<Row> rows; };
        static const std::vector<Group> left = {
            {"MOVE", {{"W A S D", "walk"}, {"Shift / Ctrl", "run / slow"}, {"N", "free fly on/off (no collision)"},
                      {"Space / C", "fly up / down (free fly, orbit)"}}},
            {"LOOK", {{"Mouse drag", "look around (left or right button)"}, {"Arrow keys", "look around"},
                      {"M", "mouse-look without dragging (Esc frees)"}, {"Tab", "orbit camera (wheel zooms)"}}},
            {"USE", {{"E or click", "what the prompt shows: doors, switches, TV, radio, taps"}, {"U", "Smart Home panel (every room)"},
                     {"E at the car", "get in / out of the Mercedes"}, {"R", "gate / garage remote"}}},
            {"DRIVE", {{"W / S", "throttle / brake, reverse"}, {"A / D", "steer"}, {"Space", "hand brake"},
                       {"Z", "after a crash: back on the road, right there"},
                       {"C  V", "driver's seat view / bonnet camera"}, {"L  I", "headlights / interior lights"},
                       {"PgUp / PgDn", "seat height (or the mouse wheel in the seat)"}, {"1 2 3 4", "music: play song 1-4 (while driving)"},
                       {"M", "music on / off (while driving)"}, {"B", "motion blur on / off (while driving)"}}},
            {"VIEWS", {{"V", "next viewpoint"}, {"B", "cinematic tour (move to take over)"}, {"Y", "replay the arrival at Silent Hill (Enter skips)"}}}};
        static const std::vector<Group> right = {
            {"LIGHT, TIME & WEATHER", {{"K", "afternoon > sunset > blue hour > night > rainy dusk"}, {"Q  J", "rain on / off  /  wind on / off"},
                              {"L / O", "all interior / exterior lights"},
                              {"P / F / T", "pool lights / fireplace / TV"}, {"X  + -", "auto exposure / exposure EV"}}},
            {"SHORTCUTS", {{"1 2 3", "entrance / dining sliders / curtains"}, {"4 5 6", "garage / balcony slider / bedroom door"}}},
            {"RENDERING", {{"F2", "performance statistics"}, {"F3 F4", "shadows / SSAO"},
                           {"F5 F6", "image light / interior probes"}, {"F7 F8", "bloom / normal maps"},
                           {"F9 F10", "tone mapper / MSAA"}, {"` then G / R", "debug views / reload shaders"}}},
            {"APP", {{"H or F1", "show / hide this panel"}, {"F11", "leave / enter fullscreen"}, {"F12", "screenshot"}, {"Esc", "quit"}}}};
        const float gap = lh * 0.8f, colGap = lh * 2.0f, groupGap = lh * 0.35f, rowH = lh * 0.92f;
        auto measureCol = [&](const std::vector<Group>& col, float& keyW, float& textW) {
            float hgt = -groupGap;
            for (const Group& g : col) {
                hgt += (g.rows.size() + 1) * rowH + groupGap;
                for (const Row& r : g.rows) { keyW = std::max(keyW, o.measure(r.key)); textW = std::max(textW, o.measure(r.what)); }
            }
            return hgt;
        };
        float k1 = 0, t1 = 0, k2 = 0, t2 = 0;
        const float h1 = measureCol(left, k1, t1), h2 = measureCol(right, k2, t2);
        const float col1W = k1 + gap + t1, col2W = k2 + gap + t2;
        const float w = std::max(col1W + colGap + col2W, o.measure("SMART VILLA  CONTROLS        camera: First person        H hides")) + 2 * pad;
        const float h = lh * 1.5f + std::max(h1, h2) + pad * 1.6f;
        const float x = pad * 2, y = std::max(pad, Hh - h - pad * 2);
        o.rect(x, y, w, h, glm::vec4(0.015f, 0.015f, 0.02f, 0.78f));
        std::string title = std::string("SMART VILLA  CONTROLS        camera: ") + m_camera.modeName() + "        H hides";
        o.text(x + pad, y + pad, title, accent);
        auto drawCol = [&](const std::vector<Group>& col, float cx, float keyW) {
            float cy = y + pad + lh * 1.5f;
            for (const Group& g : col) {
                o.text(cx, cy, g.title, glm::vec4(0.62f, 0.78f, 0.92f, 1.0f));
                cy += rowH;
                for (const Row& r : g.rows) {
                    o.text(cx, cy, r.key, accent);
                    o.text(cx + keyW + gap, cy, r.what, text);
                    cy += rowH;
                }
                cy += groupGap;
            }
        };
        drawCol(left, x + pad, k1);
        drawCol(right, x + pad + col1W + colGap, k2);
    }

    if (m_showStats) {
        const RenderSettings& s = m_renderer->settings;
        const RenderStats& st = m_renderer->stats();
        std::vector<std::string> L;
        char b[256];
        snprintf(b, sizeof(b), "%.0f FPS   %.2f ms   (V-Sync %s)", m_shownFps, m_shownMs, m_opt.vsync ? "on" : "off"); L.push_back(b);
        snprintf(b, sizeof(b), "GPU %.2f ms   %d draws (%d objects)   %.2f M tris   %d culled", m_renderer->gpuProfiler().totalMs(),
                 st.drawCalls, st.instances, st.triangles / 1e6, st.culled); L.push_back(b);
        snprintf(b, sizeof(b), "%d lights   %d shadow renders   probe faces %d   quality %s", st.lights, st.shadowRenders,
                 st.probeFacesThisFrame, "Ultra"); L.push_back(b);
        for (auto& r : m_renderer->gpuProfiler().results()) {
            snprintf(b, sizeof(b), "   %-16s %6.2f ms", r.name.c_str(), r.ms);
            L.push_back(b);
        }
        snprintf(b, sizeof(b), "RAM %.0f MB   CPU %.0f %%   VRAM %.0f / %.0f MB", m_sysSnap.processRamMB, m_sysSnap.processCpuPercent,
                 m_sysSnap.vramUsedMB, m_sysSnap.vramTotalMB); L.push_back(b);
        snprintf(b, sizeof(b), "%dx%d   %s   %s", m_renderer->width(), m_renderer->height(), m_camera.modeName(), dayPhaseName(m_villa.phase())); L.push_back(b);
        glm::vec3 p = m_camera.position();
        snprintf(b, sizeof(b), "camera (%.2f, %.2f, %.2f)   probe capture %.1f ms", p.x, p.y, p.z, st.probeCaptureMs); L.push_back(b);
        snprintf(b, sizeof(b), "tone map %s   exposure %+.2f EV %s   view %s", toneMapperName(s.toneMapper), s.exposureEV,
                 s.autoExposure ? "auto" : "manual", debugViewName(s.debugView)); L.push_back(b);
        float w = 0;
        for (auto& l : L) w = std::max(w, o.measure(l));
        w += 2 * pad;
        float h = L.size() * lh + 2 * pad;
        float x = W - w - pad * 2, y = pad * 2;
        o.rect(x, y, w, h, panel);
        for (size_t i = 0; i < L.size(); ++i) o.text(x + pad, y + pad + i * lh, L[i], i == 0 ? accent : text);
    }
    dip();   // Phase 9.1
    o.end();
}

// ---------------------------------------------------------------------------------
// Scripted screenshots (real rendered frames, used for the report)
// ---------------------------------------------------------------------------------
void Application::resetDefaults() {
    RenderSettings fresh;
    fresh.taa = m_opt.taa;
    if (const char* dv = std::getenv("SV_DEBUG_VIEW"))   // development switch: --look shots of a debug view (see DebugView)
        fresh.debugView = static_cast<DebugView>(std::clamp(std::atoi(dv), 0, static_cast<int>(DebugView::Count) - 1));
    m_renderer->invalidateHistory();
    fresh.manualExposure = m_renderer->settings.manualExposure;
    m_renderer->settings = fresh;
    m_captureOverlay = m_showHelp = m_showStats = false; m_wakeT = -1.0f; m_wakeHold = false;
    if (m_lookDrive) { m_lookDrive = m_driving = false; m_car.setAutopilot(false); }
    m_rainTarget = m_rain = m_wet = m_opt.rain ? 1.0f : 0.0f;
    for (Interactive& it : m_animator.items()) m_animator.set(it.key, false, true);
    m_animator.set("curtainL", true, true);
    m_animator.set("curtainR", true, true);
}

void Application::buildCaptureScript() {
    m_captureDir = paths::output("screenshots") + "phase4/";
    std::filesystem::create_directories(m_captureDir);
    auto view = [this](int i) {
        const CameraBookmark& b = m_scene.bookmarks[i];
        m_camera.setMode(Camera::Mode::FirstPerson);
        m_camera.noclip = true;
        m_camera.setPose(b.position, b.yawDeg, b.pitchDeg);
        m_camera.flyTo(b, 0.001f);
    };
    auto tod = [this](DayPhase p) {
        m_villa.setPhase(m_scene, p, 0.0f);
        for (LightGroup& g : m_scene.groups) g.level = g.on ? 1.0f : 0.0f;
        m_renderer->requestFullProbeCapture();
    };
    auto lockExposure = [this]() {   // comparisons use the exposure of the reference frame
        m_renderer->settings.autoExposure = false;
        m_renderer->settings.manualExposure = m_lockedExposure;
    };
    auto add = [this](const std::string& f, std::function<void()> setup, int frames = 14) {
        m_shots.push_back({f, std::move(setup), frames});
    };
    auto RS = [this]() -> RenderSettings& { return m_renderer->settings; };
    auto shot = [=](const std::string& file, DayPhase p, int v, std::function<void()> extra = {}) {
        add(file, [=] { resetDefaults(); tod(p); view(v); if (extra) extra(); m_scene.probesDirty = true; m_renderer->resetExposure(); }, 40);
    };
    auto slug = [](std::string n) {
        for (char& ch : n) ch = (ch == ' ' || ch == '&' || ch == ':') ? '_' : static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        std::string o;
        for (char ch : n) if (!(ch == '_' && !o.empty() && o.back() == '_')) o += ch;
        return o;
    };

    if (m_opt.keytest) { buildKeyTest(); return; }
    if (m_opt.entryTest) { buildEntryTest(); return; }
    if (m_opt.cockpitTest) { buildCockpitTest(); return; }
    if (m_opt.driveTest) { buildDriveTest(); return; }
    if (m_opt.resetTest) { buildResetTest(); return; }

    // --- quick shots from the command line: --look "ex,ey,ez;tx,ty,tz;fov;phase;name"
    if (!m_opt.looks.empty()) {
        for (const std::string& spec : m_opt.looks) {
            std::vector<std::string> f;
            std::stringstream ss(spec);
            for (std::string part; std::getline(ss, part, ';');) f.push_back(part);
            if (f.size() < 5) { LOG_ERROR("--look needs 'ex,ey,ez;tx,ty,tz;fov;phase;name': %s", spec.c_str()); continue; }
            if (f[0] == "wake") {   // Phase 7: "wake;T;;phase;name": the wake-up pose at T s (with the eyelids unless 'nolid')
                const float wt = static_cast<float>(std::atof(f[1].c_str()));
                const bool lids = f[4].find("nolid") == std::string::npos;
                DayPhase p = f[3] == "sunset" ? DayPhase::Sunset : f[3] == "night" ? DayPhase::Night : DayPhase::Day;
                add(f[4], [=] {
                    resetDefaults(); tod(p);
                    startWake(); m_wakeT = wt; m_wakeHold = true; updateWake(0.0f);
                    m_captureOverlay = lids;
                    m_scene.probesDirty = true; m_renderer->resetExposure();
                }, 40);
                continue;
            }
            glm::vec3 e, t;
            std::sscanf(f[0].c_str(), "%f,%f,%f", &e.x, &e.y, &e.z);
            std::sscanf(f[1].c_str(), "%f,%f,%f", &t.x, &t.y, &t.z);
            glm::vec3 d = glm::normalize(t - e);
            CameraBookmark b{f[4], e, glm::degrees(std::atan2(d.x, -d.z)), glm::degrees(std::asin(d.y)), static_cast<float>(std::atof(f[2].c_str()))};
            DayPhase p = dayPhaseFromName(f[3]);
            std::vector<std::string> open;   // optional 6th field: interactives to switch on / open ("tv,garage")
            if (f.size() > 5) { std::stringstream os(f[5]); for (std::string k; std::getline(os, k, ',');) open.push_back(k); }
            add(f[4], [=] {
                resetDefaults(); tod(p);
                for (const std::string& k : open) {
                    if (k.rfind("car@", 0) == 0) {   // Phase 9: the car standing on the mountain road at a station (m)
                        const auto& R = villa::mountainRoute();
                        const size_t i = static_cast<size_t>(std::max(0.0, std::atof(k.c_str() + 4)));
                        if (i + 1 < R.size()) {
                            const glm::vec3 d = glm::normalize(glm::vec3(R[i + 1].x - R[i].x, 0.0f, R[i + 1].z - R[i].z));
                            const glm::vec3 lane = R[i] + glm::vec3(d.z, 0.0f, -d.x) * 1.75f;   // the left lane
                            m_car.park(lane + glm::vec3(0.0f, 0.12f, 0.0f), glm::degrees(std::atan2(d.x, d.z)));
                            m_car.setLights(true);
                        }
                    } else if (k.rfind("drive@", 0) == 0) {   // Phase 10: the player's chase view at speed, started at a station (m)
                        const auto& R = villa::mountainRoute();
                        const size_t i = static_cast<size_t>(std::max(0.0, std::atof(k.c_str() + 6)));
                        if (i + 1 < R.size() && m_car.bound()) {
                            const glm::vec3 d = glm::normalize(glm::vec3(R[i + 1].x - R[i].x, 0.0f, R[i + 1].z - R[i].z));
                            m_car.park(R[i] + glm::vec3(d.z, 0.1f, -d.x) * glm::vec3(1.75f, 1.0f, 1.75f), glm::degrees(std::atan2(d.x, d.z)), 15.0f);
                            m_opt.mountainDrive = true;
                            m_autoWaypoint = 8 + static_cast<int>(i) / 4 + 2;
                            m_driving = true;
                            m_lookDrive = true;
                            m_lens = 1.0f;
                            m_car.setLights(p != DayPhase::Day);
                            m_camera.setMode(Camera::Mode::Follow);
                            m_car.resetCamera();
                        }
                    } else if (k == "rain") m_rainTarget = m_rain = m_wet = 1.0f;   // Phase 7: full rain, soaked surfaces
                    else m_animator.set(k, true, true);
                }
                if (!m_lookDrive) {
                    m_camera.setMode(Camera::Mode::FirstPerson); m_camera.noclip = true;
                    m_camera.setPose(b.position, b.yawDeg, b.pitchDeg); m_camera.flyTo(b, 0.001f);
                }
                m_scene.probesDirty = true; m_renderer->resetExposure();
            }, f.size() > 5 && f[5].find("car@") != std::string::npos ? 300 : f.size() > 5 && f[5].find("drive@") != std::string::npos ? 110 : 40);   // a placed car settles on its springs first
        }
        add("__done", [=] { glutLeaveMainLoop(); }, 1);
        return;
    }

    // --- every viewpoint in the afternoon, then the key views at sunset / blue hour / night
    for (int i = 0; i < static_cast<int>(m_scene.bookmarks.size()); ++i) {
        char b[16];
        snprintf(b, sizeof(b), "day_%02d_", i);
        shot(b + slug(m_scene.bookmarks[i].name), DayPhase::Day, i);
    }
    add("__lock_living", [=] { resetDefaults(); tod(DayPhase::Day); view(2); m_renderer->resetExposure(); }, 40);
    add("__lock_living2", [=] { m_lockedExposure = m_renderer->currentExposure(); }, 1);
    for (int i : {0, 1, 2, 9, 11}) shot("sunset_" + slug(m_scene.bookmarks[i].name), DayPhase::Sunset, i);
    for (int i : {0, 2, 6, 10}) shot("bluehour_" + slug(m_scene.bookmarks[i].name), DayPhase::BlueHour, i);
    for (int i : {0, 1, 2, 3, 5, 7, 10, 11}) shot("night_" + slug(m_scene.bookmarks[i].name), DayPhase::Night, i);
    shot("int_doors_open", DayPhase::Day, 6, [=] { for (const char* k : {"diningW", "diningE", "entrance"}) m_animator.set(k, true, true); });
    shot("int_garage_open_night", DayPhase::Night, 10, [=] { m_animator.set("garage", true, true); m_animator.set("entrance", true, true); });
    shot("int_curtains_closed", DayPhase::Sunset, 7, [=] { m_animator.set("curtainL", false, true); m_animator.set("curtainR", false, true); });
    add("ui_help_and_stats", [=] { resetDefaults(); tod(DayPhase::Day); view(2); m_renderer->resetExposure();
                                    m_captureOverlay = m_showHelp = m_showStats = true; }, 40);

    // --- feature comparisons: living room, same (locked) exposure, one feature removed
    add("c00_reference", [=] { resetDefaults(); tod(DayPhase::Day); view(2); lockExposure(); }, 40);
    add("c01_no_shadows", [=] { resetDefaults(); view(2); lockExposure(); RS().shadows = false; m_scene.probesDirty = true; }, 30);
    add("c02_no_ibl", [=] { resetDefaults(); view(2); lockExposure(); RS().ibl = false; m_scene.probesDirty = true; }, 30);
    add("c03_no_probes", [=] { resetDefaults(); view(2); lockExposure(); RS().probes = false; }, 20);
    add("c04_no_ssao", [=] { resetDefaults(); view(2); lockExposure(); RS().ssao = false; }, 20);
    add("c05_no_ssr", [=] { resetDefaults(); view(2); lockExposure(); RS().ssr = false; }, 20);
    add("c06_no_contact_shadows", [=] { resetDefaults(); view(2); lockExposure(); RS().contactShadows = false; }, 20);
    add("c07_no_bloom", [=] { resetDefaults(); view(2); lockExposure(); RS().bloom = false; }, 20);
    add("c08_tonemap_none", [=] { resetDefaults(); view(2); lockExposure(); RS().toneMapper = ToneMapper::None; }, 20);
    // --- debug views (labelled in the file name; never mistaken for final frames)
    add("debug_base_colour", [=] { resetDefaults(); view(2); RS().debugView = DebugView::Albedo; }, 12);
    add("debug_normals", [=] { resetDefaults(); view(2); RS().debugView = DebugView::Normals; }, 8);
    add("debug_roughness", [=] { resetDefaults(); view(2); RS().debugView = DebugView::Roughness; }, 8);
    add("debug_ambient_occlusion", [=] { resetDefaults(); view(2); RS().debugView = DebugView::AmbientOcclusion; }, 8);
    add("debug_light_complexity_night", [=] { resetDefaults(); tod(DayPhase::Night); view(0); RS().debugView = DebugView::LightComplexity; }, 20);
    if (!m_opt.captureOnly.empty()) {
        std::vector<Shot> keep;
        for (Shot& sh : m_shots)
            if (sh.file.find(m_opt.captureOnly) != std::string::npos || sh.file.rfind("__", 0) == 0) keep.push_back(std::move(sh));
        m_shots = std::move(keep);
    }
    add("__done", [=] { writeValidationReport(); glutLeaveMainLoop(); }, 1);
}

// ---------------------------------------------------------------------------------
// --keytest: the controls, exercised through the same GLUT keyboard callbacks a physical
// key press reaches (sKeyDown / sKeyUp / sSpecialDown), from the normal interactive start.
// Only the OS delivery is skipped. Every step logs the resulting state and saves a frame
// with the overlay (help panel, toasts, hover prompt) to screenshots/phase4/keytest/.
// ---------------------------------------------------------------------------------
// --entrytest (Phase 6 hotfix): walk up to the parked car as the session starts (garage
// closed), press E, and save the first frames of the driving camera one by one, then the
// same after driving into the open garage, getting out and back in (camera behind the car
// in the open bay), to screenshots/phase4/entrytest/. The camera pose is logged per frame.
void Application::buildEntryTest() {
    m_captureDir = paths::output("screenshots") + "phase4/entrytest/";
    std::filesystem::create_directories(m_captureDir);
    auto press = [](unsigned char k) { Win32Keyboard::msgVk = 0x10000; sKeyDown(k, 0, 0); sKeyUp(k, 0, 0); };
    auto shot = [this](const std::string& name, std::function<void()> act, int frames) {
        m_shots.push_back({name, [this, act] { m_captureOverlay = true; if (act) act(); }, frames});
        m_shots.push_back({"__log_" + name, [this, name] {
            glm::vec3 p = m_camera.position(), c = m_car.position();
            LOG_INFO("entry %-10s cam (%.2f, %.2f, %.2f) yaw %.1f pitch %.1f | car (%.2f, %.2f, %.2f) | %s", name.c_str(), p.x, p.y, p.z,
                     m_camera.yawDeg(), m_camera.pitchDeg(), c.x, c.y, c.z, m_driving ? "driving" : "walking");
        }, 1});
    };
    auto pose = [this](glm::vec3 p, float yaw, float pitch) {
        m_camera.setMode(Camera::Mode::FirstPerson); m_camera.noclip = false;
        m_camera.setPose(p, yaw, pitch); m_camera.flyTo(CameraBookmark{"", p, yaw, pitch, 62.0f}, 0.001f);
    };
    for (int set = 0; set < 3; ++set) {
        std::string s = set == 0 ? "a" : set == 1 ? "b" : "c";
        if (set == 0) shot("a00_walk", [=] { pose({11.35f, 1.65f, -11.0f}, 90.0f, -10.0f); }, 60);
        else if (set == 2) {   // car parked inside the open garage (nose in), walker beside it
            shot("c00_park", [=] { m_car.park({13.25f, 0.0f, -2.6f}, 0.0f); }, 60);
            shot("c00_walk", [=] { pose({14.95f, 1.65f, -2.4f}, -90.0f, -10.0f); }, 60);
        } else {   // garage open, car parked nose-out just inside the door line, walker beside it
            shot("b00_walk", [=] {   // garage open: the camera behind the car would be in the bay
                m_animator.set("garage", true, true);
                pose({11.35f, 1.65f, -11.0f}, 90.0f, -10.0f);
            }, 90);
        }
        shot(s + "01_e", [=] { press('e'); }, 1);
        for (int i = 2; i <= 12; ++i) shot(s + (i < 10 ? "0" : "") + std::to_string(i), nullptr, 1);
        shot(s + "20", nullptr, 8);
        shot(s + "40", nullptr, 20);
        shot(s + "90", nullptr, 50);
        shot(s + "99_out", [=] { press('e'); }, 30);
    }
    m_shots.push_back({"__done", [this] { glutLeaveMainLoop(); }, 1});
}

void Application::buildKeyTest() {
    m_captureDir = paths::output("screenshots") + "phase4/keytest/";
    std::filesystem::create_directories(m_captureDir);
    auto press = [](unsigned char k) { Win32Keyboard::msgVk = 0x10000; sKeyDown(k, 0, 0); sKeyUp(k, 0, 0); };
    auto down = [](unsigned char k) { Win32Keyboard::msgVk = 0x10000; sKeyDown(k, 0, 0); };
    auto up = [](unsigned char k) { Win32Keyboard::msgVk = 0x10000; sKeyUp(k, 0, 0); };
    auto special = [](int k) { sSpecialDown(k, 0, 0); sSpecialUp(k, 0, 0); };
    auto state = [this](const std::string& step) {
        auto on = [this](const char* k) { Interactive* it = m_animator.find(k); return it ? (it->open() ? "on" : "off") : "?"; };
        glm::vec3 p = m_camera.position();
        glm::vec3 cp = m_car.position();
        LOG_INFO("keytest %-16s cam (%.2f, %.2f, %.2f) %s%s | car (%.2f, %.2f, %.2f) %.1f km/h gear %d %s | gate %s | tv %s garage %s curtains %s entrance %s radio %s | rain %.2f wet %.2f | quality %s | %s | help %d | hover %s | window %dx%d | toast \"%s\"",
                 step.c_str(), p.x, p.y, p.z, m_camera.modeName(), m_camera.noclip ? " noclip" : "", cp.x, cp.y, cp.z, m_car.speedKmh(),
                 m_car.gear(), m_driving ? "DRIVING" : "parked", on("gate"), on("tv"), on("garage"), on("curtainL"),
                 on("entrance"), on("radio"), m_rain, m_wet, "Ultra", dayPhaseName(m_villa.phase()), m_showHelp ? 1 : 0,
                 m_hover >= 0 ? m_animator.items()[m_hover].name.c_str() : "-", glutGet(GLUT_WINDOW_WIDTH), glutGet(GLUT_WINDOW_HEIGHT), m_toast.c_str());
    };
    auto step = [&, state](const std::string& name, std::function<void()> act, int frames) {
        m_shots.push_back({name, [this, act] { m_captureOverlay = true; if (act) act(); }, frames});
        m_shots.push_back({"__state_" + name, [state, name] { state(name); }, 1});
    };
    auto pose = [this](glm::vec3 p, float yaw, float pitch) {
        m_camera.setMode(Camera::Mode::FirstPerson); m_camera.noclip = false;
        m_camera.setPose(p, yaw, pitch); m_camera.flyTo(CameraBookmark{"", p, yaw, pitch, 62.0f}, 0.001f);
    };
    step("k00_start", [this] { m_showHelp = true; }, 60);   // as an interactive session starts
    step("k01_h_hides_help", [=] { press('h'); }, 10);
    step("k02_w_walk_1s", [=] { down('w'); }, 60);
    step("k03_w_released", [=] { up('w'); }, 10);
    step("k04_left_arrow_turn", [=] { sSpecialDown(GLUT_KEY_LEFT, 0, 0); }, 30);
    step("k05_q_rain_on", [=] { sSpecialUp(GLUT_KEY_LEFT, 0, 0); press('q'); }, 10);
    step("k06_rain_falling", nullptr, 400);
    step("k07_q_rain_off", [=] { press('q'); }, 10);
    step("k08_rain_stopped", nullptr, 400);
    step("k08_j_wind_off", [=] { press('j'); }, 120);   // Phase 8.3: the vegetation settles over 1.5 s
    step("k08_j_wind_on", [=] { press('j'); }, 30);
    step("k09_v_next_view", [=] { press('v'); }, 90);
    // living room, facing the TV: hover prompt, E toggles it; T toggles it back
    step("k10_face_tv", [=] { pose({-7.0f, 1.65f, -2.2f}, 0.0f, 5.0f); }, 30);
    step("k11_e_tv_on", [=] { press('e'); }, 20);
    step("k12_t_tv_off", [=] { press('t'); }, 20);
    step("k13_t_tv_on", [=] { press('t'); }, 20);
    // garage (4) and bedroom curtains (3)
    step("k14_4_garage", [=] { press('t'); pose({10.5f, 1.65f, -13.0f}, 159.0f, -1.0f); press('4'); }, 150);
    step("k15_3_curtains", [=] { pose({4.0f, 3.6f + 1.65f, 1.6f}, 180.0f, -5.0f); press('3'); }, 150);
    // stairs: walk up the 20 risers from the hall (collision on, gravity on)
    step("k16_stair_bottom", [=] { press('3'); pose({0.41f, 1.65f, 5.45f}, 0.0f, 0.0f); }, 20);
    step("k17_stair_climb", [=] { down('w'); }, 40);
    for (int i = 0; i < 8; ++i) step("k17_climb_" + std::to_string(i), nullptr, 40);
    step("k18_stair_top", [=] { up('w'); }, 20);
    step("k18_descend", [=] { pose({0.41f, 3.6f + 1.65f, -0.9f}, 180.0f, -10.0f); down('w'); }, 40);
    for (int i = 0; i < 4; ++i) step("k18_descend_" + std::to_string(i), nullptr, 40);
    step("k18_descended", [=] { up('w'); }, 20);
    step("k19_k_time_of_day", [=] { press('k'); }, 300);
    step("k20_f11_fullscreen", [=] { special(GLUT_KEY_F11); }, 60);
    step("k21_f11_windowed", [=] { special(GLUT_KEY_F11); }, 60);
    step("k22_f1_help", [=] { special(GLUT_KEY_F1); }, 10);
    // Phase 5: doors on the first floor (walk through the master bedroom door with Jolt)
    step("k30_master_door_closed", [=] { special(GLUT_KEY_F1); pose({2.0f, 3.6f + 1.65f, -0.8f}, 180.0f, -5.0f); }, 30);
    step("k31_e_open", [=] { press('e'); }, 90);
    step("k32_walk_in", [=] { down('w'); }, 90);
    step("k33_inside", [=] { up('w'); }, 10);
    step("k34_u_panel", [=] { press('u'); }, 20);
    step("k35_panel_enter", [=] { press(13); }, 20);
    step("k36_panel_close", [=] { press('u'); }, 10);
    // the garage remote on foot: walking up the driveway towards the garage, then facing away
    step("k37_walk_remote_garage", [=] { pose({13.2f, 1.65f, -24.0f}, 180.0f, -5.0f); press('r'); }, 270);
    step("k38_walk_remote_close", [=] { press('r'); }, 270);
    // the car: walk to the driver's door, get in, open the gate, drive out, brake, get out
    step("k40_at_car", [=] { pose({11.35f, 1.65f, -11.0f}, 90.0f, -10.0f); }, 30);
    step("k41_e_get_in", [=] { press('e'); }, 60);
    step("k42_r_gate", [=] { press('r'); }, 440);   // the gate takes 7 s
    step("k43_w_drive", [=] { down('w'); }, 120);
    for (int i = 0; i < 3; ++i) step("k43_drive_" + std::to_string(i), nullptr, 60);
    step("k44_space_brake", [=] { up('w'); down(' '); }, 150);
    step("k45_stopped", [=] { up(' '); }, 30);
    step("k45_q_rain_on", [=] { press('q'); }, 400);   // Phase 7: no drops inside the cabin
    step("k46_c_cockpit", [=] { press('c'); }, 30);
    step("k47_c_chase", [=] { press('c'); }, 10);
    step("k47_2_music_abd", [=] { press('2'); }, 30);     // Phase 7: car stereo keys (no audio device in tests)
    step("k47_m_music_pause", [=] { press('m'); }, 10);
    step("k47_q_rain_off", [=] { press('q'); }, 10);
    step("k47_j_wind_off", [=] { press('j'); }, 30);     // Phase 8.3: J also works from the driver's seat
    step("k47_j_wind_on", [=] { press('j'); }, 10);
    step("k48_d_steer_right", [=] { down('w'); down('d'); }, 120);
    step("k49_release", [=] { up('w'); up('d'); down(' '); }, 200);
    step("k50_e_get_out", [=] { up(' '); press('e'); }, 60);
    step("k51_walk_1_entrance", [=] { press('1'); }, 30);   // on foot 1-4 are the Smart Home shortcuts again
    // Phase 7: the bedside radio
    step("k52_face_radio", [=] { pose({2.75f, 3.6f + 1.62f, 1.35f}, 13.0f, -48.0f); }, 30);
    step("k53_e_radio", [=] { press('e'); }, 20);
    step("k54_e_radio_off", [=] { press('e'); }, 20);
    m_shots.push_back({"__done", [this] { writeValidationReport(); glutLeaveMainLoop(); }, 1});
}

// ---------------------------------------------------------------------------------
// --cockpittest (Phase 8): the driver's seat, played through the same keyboard callbacks
// as --keytest. Walk to the car, get in, glide to the seat, wait for the needle sweep,
// open the gate, launch, accelerate, steer right and left, brake hard, look left / right /
// down at the cluster with a left-button mouse drag (injected per frame into the input
// state, as the GLUT motion callback would), headlights on, night, glide back out to the
// chase camera, get out. Each step saves a frame to screenshots/phase8/cockpit/ and logs
// the camera (in the car's frame), the head model and what the instruments show.
// ---------------------------------------------------------------------------------
// --drivetest (Phase 8.4): the driving dynamics, through the keyboard callbacks. Get in at the
// villa, then the car is set down on the mountain road: a nitro run on the straightest
// stretch, a hand-brake drift on the plaza, and a run straight on into the sharpest bend
// (a barrier impact). Each step saves a chase-camera frame to screenshots/phase8/drive/ and
// logs speed, slip angle, drift, nitro and the tank.
void Application::buildDriveTest() {
    m_captureDir = paths::output("screenshots") + "phase8/drive/";
    std::filesystem::create_directories(m_captureDir);
    auto press = [](unsigned char k) { Win32Keyboard::msgVk = 0x10000; sKeyDown(k, 0, 0); sKeyUp(k, 0, 0); };
    auto down = [](unsigned char k) { Win32Keyboard::msgVk = 0x10000; sKeyDown(k, 0, 0); };
    auto up = [](unsigned char k) { Win32Keyboard::msgVk = 0x10000; sKeyUp(k, 0, 0); };
    auto state = [this](const std::string& step) {
        const VehicleState& v = m_car.vehicle();
        glm::vec3 c = m_car.position();
        LOG_INFO("drive %-20s car (%.1f, %.1f, %.1f) %.1f km/h gear %d rpm %.0f | slip %.1f deg yaw %.2f rad/s drift %.2f | nitro %s tank %.2f%s | fx %zu",
                 step.c_str(), c.x, c.y, c.z, m_car.speedKmh(), m_car.gear(), m_car.rpm(), glm::degrees(v.bodySlip), v.yawRate, v.drift,
                 m_car.nitroOn() ? "ON" : "off", m_car.nitroTank(), m_car.nitroLocked() ? " (refill)" : "", m_renderer->effects.size());
    };
    auto step = [&, state](const std::string& name, std::function<void()> act, int frames) {
        m_shots.push_back({name, [this, act] { m_captureOverlay = true; if (act) act(); }, frames});
        m_shots.push_back({"__state_" + name, [state, name] { state(name); }, 1});
    };
    auto pose = [this](glm::vec3 p, float yaw, float pitch) {
        m_camera.setMode(Camera::Mode::FirstPerson); m_camera.noclip = false;
        m_camera.setPose(p, yaw, pitch); m_camera.flyTo(CameraBookmark{"", p, yaw, pitch, 62.0f}, 0.001f);
    };
    const auto& r = villa::mountainRoute();
    if (r.size() < 40) { m_shots.push_back({"__done", [this] { glutLeaveMainLoop(); }, 1}); return; }
    const std::vector<glm::vec3>* rp = &r;   // the route outlives the steps; this function's locals do not
    auto heading = [rp](size_t i) {
        const auto& q = *rp;
        glm::vec3 d = q[std::min(i + 1, q.size() - 1)] - q[i > 0 && i + 1 >= q.size() ? i - 1 : i];
        return glm::normalize(glm::vec2(d.x, d.z));
    };
    std::vector<float> s(r.size(), 0.0f);
    for (size_t i = 1; i < r.size(); ++i) s[i] = s[i - 1] + glm::length(glm::vec2(r[i].x - r[i - 1].x, r[i].z - r[i - 1].z));
    auto ahead = [&](size_t i, float dist) { size_t j = i; while (j + 1 < r.size() && s[j] - s[i] < dist) ++j; return j; };
    // straightest 120 m (least heading change), and the sharpest 25 m bend
    size_t straight = 0, bend = 0;
    float bestS = 1e9f, bestB = -1.0f;
    for (size_t i = 10; ahead(i, 120.0f) + 2 < r.size(); ++i) {
        size_t j = ahead(i, 120.0f);
        float turn = 0.0f;
        for (size_t k = i; k < j; ++k) turn += std::acos(std::clamp(glm::dot(heading(k), heading(k + 1)), -1.0f, 1.0f));
        if (turn < bestS) { bestS = turn; straight = i; }
        size_t b = ahead(i, 25.0f);
        float sharp = std::acos(std::clamp(glm::dot(heading(i), heading(b)), -1.0f, 1.0f));
        if (s[i] > 80.0f && sharp > bestB) { bestB = sharp; bend = i; }
    }
    auto placeAt = [this, rp, heading](size_t i, float lateral) {
        const auto& q = *rp;
        glm::vec2 t = heading(i), left{t.y, -t.x};
        glm::vec2 p = glm::vec2(q[i].x, q[i].z) + left * lateral;
        m_car.park({p.x, q[i].y + 0.25f, p.y}, glm::degrees(std::atan2(t.x, t.y)));
        m_car.clearEffects();
        m_car.resetCamera();
    };
    // a guardrail beside the road ~60-140 m along: the car is aimed at it at 30 degrees from 18 m
    glm::vec3 rail(0.0f);
    glm::vec2 railT(0.0f, 1.0f);
    float railRoadY = 0.0f;
    glm::vec2 railR(0.0f);
    {
        const auto& tri = m_scene.barrierTriangles;
        float best = 1e9f;
        for (size_t i = ahead(straight, 60.0f); i < ahead(straight, 140.0f); i += 2) {
            glm::vec2 R(r[i].x, r[i].z);
            for (size_t k = 0; k + 2 < tri.size(); k += 3) {
                glm::vec3 c = (tri[k] + tri[k + 1] + tri[k + 2]) / 3.0f;
                float lat = glm::length(glm::vec2(c.x, c.z) - R), dy = c.y - r[i].y;
                if (lat < 3.0f || lat > 6.5f || dy < 0.2f || dy > 0.9f) continue;
                float score = std::abs(lat - 4.5f) + std::abs(static_cast<float>(i - ahead(straight, 100.0f))) * 0.05f;
                if (score < best) { best = score; rail = c; railT = heading(i); railRoadY = r[i].y; railR = R; }
            }
            if (best < 0.6f) break;
        }
    }
    LOG_INFO("drivetest: straight from sample %zu (turn %.1f deg over 120 m), guardrail at (%.1f, %.1f, %.1f)",
             straight, glm::degrees(bestS), rail.x, rail.y, rail.z);
    (void)bend;
    // the plaza (34 x 24 m, flat) starts where the route ends: run up from just before it
    const glm::vec2 plazaT = glm::normalize(glm::vec2(r.back().x - r[r.size() - 5].x, r.back().z - r[r.size() - 5].z));
    const glm::vec3 plazaStart = r.back() - glm::vec3(plazaT.x, 0.0f, plazaT.y) * 3.0f;

    step("d00_at_car", [=] { pose({11.35f, 1.65f, -11.0f}, 90.0f, -10.0f); }, 30);
    step("d01_e_get_in", [=] { press('e'); }, 40);
    // nitro run on the straight
    step("d02_on_straight", [=] { placeAt(straight, 1.75f); }, 60);
    step("d03_launch", [=] { down('w'); }, 70);
    step("d04_nitro_on", [=] { sSpecialDown(GLUT_KEY_SHIFT_L, 0, 0); }, 20);
    step("d05_nitro_flames", nullptr, 25);
    step("d06_nitro_more", nullptr, 40);
    step("d07_nitro_off", [=] { sSpecialUp(GLUT_KEY_SHIFT_L, 0, 0); }, 10);
    step("d08_lift_pop", [=] { up('w'); }, 4);
    step("d09_brake", [=] { down('s'); }, 90);
    step("d10_stopped", [=] { up('s'); }, 30);
    // hand-brake drift on the plaza
    step("d20_plaza_runup", [=] {
        m_car.park(plazaStart + glm::vec3(0.0f, 0.3f, 0.0f), glm::degrees(std::atan2(plazaT.x, plazaT.y)));
        m_car.clearEffects();
        m_car.resetCamera();
    }, 60);
    step("d21_accelerate", [=] { down('w'); sSpecialDown(GLUT_KEY_SHIFT_L, 0, 0); }, 105);
    step("d22_handbrake_right", [=] { sSpecialUp(GLUT_KEY_SHIFT_L, 0, 0); down('d'); down(' '); }, 14);
    step("d23_drift_entry", [=] { up(' '); }, 12);
    step("d24_countersteer", [=] { up('d'); down('a'); }, 10);
    step("d25_drift_hold", [=] { up('a'); }, 16);
    step("d26_drift_late", nullptr, 16);
    step("d27_straighten", [=] { up('a'); up('w'); down(' '); }, 70);
    step("d28_settled", [=] { up(' '); }, 40);
    step("d29_burnout", [=] { down('w'); down('a'); }, 60);
    step("d30_donut", nullptr, 50);
    step("d31_stop", [=] { up('w'); up('a'); down(' '); }, 90);
    // into a guardrail at 30 degrees: impact, sparks, scraping along it, shake
    step("d40_crash_run", [=] {
        up(' ');
        glm::vec2 B(rail.x, rail.z), t = railT, n = glm::normalize(B - railR);
        glm::vec2 side = glm::dot(n, glm::vec2(t.y, -t.x)) > 0.0f ? glm::vec2(t.y, -t.x) : glm::vec2(-t.y, t.x);   // towards the rail
        glm::vec2 h = glm::normalize(t * std::cos(glm::radians(30.0f)) + side * std::sin(glm::radians(30.0f)));
        glm::vec2 p = B - h * 11.0f;
        m_car.park({p.x, railRoadY + 0.3f, p.y}, glm::degrees(std::atan2(h.x, h.y)));
        m_car.clearEffects();
        m_car.resetCamera();
    }, 60);
    step("d41_full_throttle", [=] { down('w'); sSpecialDown(GLUT_KEY_SHIFT_L, 0, 0); }, 40);
    step("d42_approach", nullptr, 20);
    for (int i = 0; i < 12; ++i) step("d43_impact_" + std::string(i < 10 ? "0" : "") + std::to_string(i), nullptr, 4);
    step("d44_release", [=] { up('w'); sSpecialUp(GLUT_KEY_SHIFT_L, 0, 0); down(' '); }, 60);
    step("d45_after", [=] { up(' '); }, 30);
    step("d46_e_get_out", [=] { press('e'); }, 20);
    m_shots.push_back({"__done", [this] { writeValidationReport(); glutLeaveMainLoop(); }, 1});
}

// --resettest (Phase 10.2): the closed gate, runs off the road at four places and a roll-over, each
// followed by Z through the keyboard callback; then W, to see that the car drives on. Logs where
// the car was, where it stands again and how upright it is; frames in screenshots/phase10/reset/.
void Application::buildResetTest() {
    m_captureDir = paths::output("screenshots") + "phase10/reset/";
    std::filesystem::create_directories(m_captureDir);
    auto press = [](unsigned char k) { Win32Keyboard::msgVk = 0x10000; sKeyDown(k, 0, 0); sKeyUp(k, 0, 0); };
    auto down = [](unsigned char k) { Win32Keyboard::msgVk = 0x10000; sKeyDown(k, 0, 0); };
    auto up = [](unsigned char k) { Win32Keyboard::msgVk = 0x10000; sKeyUp(k, 0, 0); };
    auto step = [this](const std::string& name, std::function<void()> act, int frames) {
        m_shots.push_back({name, [this, act] { m_captureOverlay = true; if (act) act(); }, frames});
        m_shots.push_back({"__state_" + name, [this, name] {
            const glm::vec3 c = m_car.position(), f = m_car.forward();
            const auto& r = villa::mountainRoute();
            size_t i = 0;
            for (size_t k = 0; k < r.size(); ++k) if (glm::distance(r[k], c) < glm::distance(r[i], c)) i = k;
            const glm::vec3 t = r.size() > 2 ? glm::normalize(r[std::min(i + 1, r.size() - 1)] - r[i > 0 ? i - 1 : 0]) : glm::vec3(0, 0, 1);
            LOG_INFO("reset %-16s car (%.1f, %.2f, %.1f) %.1f km/h up %.2f | route sample %zu, %.1f m away, nose along it %.2f | toast \"%s\"", name.c_str(),
                     c.x, c.y, c.z, m_car.speedKmh(), (m_car.vehicle().rotation * glm::vec3(0, 1, 0)).y, i, r.empty() ? 0.0f : glm::distance(r[i], c), glm::dot(f, t), m_toast.c_str());
        }, 1});
    };
    auto onRoute = [this](size_t i, float way, float turnDeg, float speed) {   // in the left lane, turned towards the edge
        const auto& r = villa::mountainRoute();
        const glm::vec3 d = glm::normalize(r[i + 1] - r[i]) * way;
        m_car.park(r[i] + glm::vec3(d.z, 0.0f, -d.x) * 1.75f + glm::vec3(0.0f, 0.25f, 0.0f), glm::degrees(std::atan2(d.x, d.z)) + turnDeg, speed);
        m_car.clearEffects();
        m_car.resetCamera();
    };
    step("r00_get_in", [this] { enterCar(); }, 30);
    // down the driveway into the closed gate
    step("r01_gate_run", [=] { down('w'); }, 260);
    step("r02_gate_z", [=] { up('w'); press('z'); }, 60);
    if (villa::mountainRoute().size() > 5000) {
        int n = 0;
        for (size_t i : {size_t(400), size_t(1500), size_t(3000), size_t(4500)})
            for (float way : {1.0f, -1.0f}) {
                const std::string s = "r1" + std::to_string(n++) + "_";
                step(s + "driving", [=] { onRoute(i, way, 0.0f, 14.0f); down('w'); }, 40);
                step(s + "off", [=] { down(n % 2 ? 'a' : 'd'); }, 200);
                step(s + "z", [=] { up('w'); up('a'); up('d'); press('z'); }, 60);
                step(s + "drive_on", [=] { down('w'); }, 60);
                step(s + "stop", [=] { up('w'); down(' '); }, 60);
                step(s + "ready", [=] { up(' '); }, 2);
            }
        step("r30_on_road", [=] { onRoute(2500, 1.0f, 0.0f, 0.0f); }, 60);
        step("r31_rolled", [this] {   // dropped on its roof
            const glm::vec3 p = m_car.position(), f = m_car.forward();
            m_physics.resetVehicle(p + glm::vec3(0.0f, 1.8f, 0.0f), glm::angleAxis(std::atan2(f.x, f.z), glm::vec3(0, 1, 0)) * glm::angleAxis(3.1f, glm::vec3(0, 0, 1)));
        }, 90);
        step("r32_rolled_z", [=] { press('z'); }, 60);
        step("r33_drive_on", [=] { down('w'); }, 90);
        step("r34_z_moving", [=] { press('z'); }, 1);   // at speed, with W held
        step("r35_release", [=] { up('w'); }, 30);
    }
    m_shots.push_back({"__done", [] { glutLeaveMainLoop(); }, 1});
}

void Application::buildCockpitTest() {
    m_captureDir = paths::output("screenshots") + "phase8/cockpit/";
    auto special = [](int k) { sSpecialDown(k, 0, 0); sSpecialUp(k, 0, 0); };
    std::filesystem::create_directories(m_captureDir);
    auto press = [](unsigned char k) { Win32Keyboard::msgVk = 0x10000; sKeyDown(k, 0, 0); sKeyUp(k, 0, 0); };
    auto down = [](unsigned char k) { Win32Keyboard::msgVk = 0x10000; sKeyDown(k, 0, 0); };
    auto up = [](unsigned char k) { Win32Keyboard::msgVk = 0x10000; sKeyUp(k, 0, 0); };
    auto drag = [this](float dx, float dy) {
        m_testDrag = glm::vec2(dx, dy);
        if (dx == 0.0f && dy == 0.0f) m_in.mouseDown[0] = false;
    };
    auto state = [this](const std::string& step) {
        const CarCockpit& c = m_car.cabin();
        const VehicleState& v = m_car.vehicle();
        glm::vec3 p = m_camera.position();
        glm::vec3 e = glm::vec3(glm::inverse(m_car.bodyMatrix()) * glm::vec4(p, 1.0f));
        glm::vec3 h = m_car.headOffset() * 1000.0f;
        glm::vec2 look = m_car.headLook();
        LOG_INFO("cockpit %-22s %s %-7s blend %.2f | eye in car (%.3f, %.3f, %.3f) yaw %.1f pitch %.1f roll %.2f fov %.1f | "
                 "head (%.1f, %.1f) deg offset (%.1f, %.1f, %.1f) mm | %.1f km/h %.0f rpm gear %d steer %.2f deg | "
                 "rim %.1f deg  needles speed %.1f rpm %.1f  display %d '%c' | seat %.3f | interior %d exposure view %.2f EV | toast \"%s\"",
                 step.c_str(), m_driving ? "DRIVING" : "walking", m_car.cockpit() ? "seat" : m_car.hood() ? "bonnet" : "chase", m_car.viewBlend(), e.x, e.y, e.z,
                 m_camera.yawDeg(), m_camera.pitchDeg(), m_camera.rollDeg(), m_camera.fovDeg(), look.x, look.y, h.x, h.y, h.z,
                 m_car.speedKmh(), m_car.rpm(), m_car.gear(), -glm::degrees(v.steer), c.rimDeg(), c.speedNeedleDeg(), c.tachNeedleDeg(),
                 c.shownSpeed(), c.gearGlyph(), m_car.seatLift(), static_cast<int>(m_car.cabinLights()), m_renderer->viewExposureEV, m_toast.c_str());
    };
    auto step = [&, state](const std::string& name, std::function<void()> act, int frames) {
        m_shots.push_back({name, [this, act] { m_captureOverlay = true; if (act) act(); }, frames});
        m_shots.push_back({"__state_" + name, [state, name] { state(name); }, 1});
    };
    auto pose = [this](glm::vec3 p, float yaw, float pitch) {
        m_camera.setMode(Camera::Mode::FirstPerson); m_camera.noclip = false;
        m_camera.setPose(p, yaw, pitch); m_camera.flyTo(CameraBookmark{"", p, yaw, pitch, 62.0f}, 0.001f);
    };
    step("c00_at_car", [=] { pose({11.35f, 1.65f, -11.0f}, 90.0f, -10.0f); }, 30);
    step("c01_e_get_in_chase", [=] { press('e'); }, 40);
    step("c02_c_glide_0.17s", [=] { press('c'); }, 10);
    step("c03_glide_0.33s", nullptr, 10);
    step("c04_glide_0.50s", nullptr, 10);
    step("c05_seat", nullptr, 30);
    step("c06_seat_idle", nullptr, 90);   // the ignition sweep is over
    // lighting breakdown of the cabin (labelled debug views)
    step("c06a_debug_direct", [this] { m_renderer->settings.debugView = DebugView::DirectOnly; }, 4);
    step("c06b_debug_indirect", [this] { m_renderer->settings.debugView = DebugView::IndirectOnly; }, 4);
    step("c06c_debug_reflections", [this] { m_renderer->settings.debugView = DebugView::Reflections; }, 4);
    step("c06d_debug_albedo", [this] { m_renderer->settings.debugView = DebugView::Albedo; }, 4);
    step("c06e_final", [this] { m_renderer->settings.debugView = DebugView::None; }, 30);
    step("c07_r_gate", [=] { press('r'); }, 440);
    step("c08_w_launch_0.5s", [=] { down('w'); }, 30);
    step("c09_w_1.5s", nullptr, 60);
    step("c09a_v_bonnet_road", [=] { press('v'); }, 60);   // the same stretch from the bonnet ...
    step("c09b_c_seat_road", [=] { press('c'); }, 60);     // ... and back in the seat
    step("c10_w_5s", nullptr, 90);   // straight out through the gate
    step("c11_d_steer_right", [=] { down('d'); }, 18);
    step("c12_a_steer_left", [=] { up('d'); down('a'); }, 30);
    step("c12_straight", [=] { up('a'); }, 30);
    step("c13_brake_0.33s", [=] { up('w'); down(' '); }, 20);
    step("c14_brake_stopped", nullptr, 160);
    step("c14a_pgdn_seat_lowest", [=] { for (int i = 0; i < 3; ++i) special(GLUT_KEY_PAGE_DOWN); }, 60);
    step("c14b_pgup_seat_highest", [=] { for (int i = 0; i < 6; ++i) special(GLUT_KEY_PAGE_UP); }, 60);
    step("c14c_pgdn_seat_default", [=] { for (int i = 0; i < 2; ++i) special(GLUT_KEY_PAGE_DOWN); }, 60);
    step("c14d_v_bonnet_glide", [=] { press('v'); }, 20);
    step("c14e_bonnet", nullptr, 50);
    step("c14f_bonnet_drive", [=] { up(' '); down('w'); }, 70);
    step("c14g_c_seat_from_bonnet", [=] { up('w'); down(' '); press('c'); }, 80);
    step("c14h_seat_default_road", nullptr, 10);
    step("c15_look_left", [=] { up(' '); drag(-14.0f, 0.0f); }, 40);
    step("c16_look_right", [=] { drag(14.0f, 0.0f); }, 80);
    step("c16a_look_back", nullptr, 70);   // still dragging: over the shoulder to the rear window
    step("c17_released_hold", [=] { drag(0.0f, 0.0f); }, 20);
    step("c18_recentred", nullptr, 150);
    step("c19_look_down_cluster", [=] { drag(0.0f, 6.0f); }, 15);
    step("c20_l_lights", [=] { drag(0.0f, 0.0f); press('l'); }, 20);
    step("c21_hand_brake", [=] { down(' '); }, 20);
    step("c22_k_night", [=] { up(' '); press('k'); press('k'); press('k'); }, 330);
    step("c23_night_drive", [=] { down('w'); }, 150);
    step("c23a_i_interior_full", [=] { up('w'); down(' '); press('i'); }, 90);
    step("c23b_i_interior_off", [=] { press('i'); }, 90);
    step("c23c_i_interior_ambient", [=] { press('i'); }, 90);
    step("c23d_night_look_left", [=] { drag(-14.0f, 0.0f); }, 40);
    step("c23e_night_drive_on", [=] { drag(0.0f, 0.0f); up(' '); down('w'); }, 120);
    step("c23f_v_bonnet_night", [=] { press('v'); }, 60);
    step("c23g_c_seat_night", [=] { press('c'); }, 50);
    step("c24_c_glide_out_0.17s", [=] { press('c'); }, 10);
    step("c25_glide_out_0.50s", nullptr, 20);
    step("c26_chase", [=] { up('w'); down(' '); }, 120);
    step("c27_c_seat_again", [=] { up(' '); press('c'); }, 60);
    step("c28_e_get_out", [=] { press('c'); }, 60);
    step("c29_out", [=] { press('e'); }, 30);
    m_shots.push_back({"__done", [this] { writeValidationReport(); glutLeaveMainLoop(); }, 1});
}

void Application::stepCapture() {
    if (m_shotIndex >= m_shots.size()) return;
    Shot& s = m_shots[m_shotIndex];
    if (m_shotFrame == 0 && s.setup) s.setup();
    if (m_lookDrive) stepAutopilot();
    if (++m_shotFrame >= s.frames) {
        if (s.file.rfind("__", 0) != 0) {
            m_renderer->saveScreenshot(m_captureDir + s.file + ".png");
            LOG_INFO("shot %-40s exposure %.4f  adapted log2 luminance %.2f", s.file.c_str(), m_renderer->currentExposure(),
                     std::log2(std::max(1e-6f, m_renderer->adaptedLuminance())));
        }
        m_shotIndex++;
        m_shotFrame = 0;
    }
}

void Application::writeValidationReport() {
    std::ofstream f(paths::output("benchmark") + "capture_validation.txt");
    f << "screenshots: " << m_shots.size() - 2 << "\n";
    f << "GL errors (glGetError) at end: " << checkGLErrors("capture end") << "\n";
    f << "GL debug messages (high/medium): " << glDebugMessageCount() << "\n";
    f << "logged errors: " << logErrorCount() << "\n";
    f << "probe captures: " << m_renderer->stats().probeCaptures << ", last " << m_renderer->stats().probeCaptureMs << " ms\n";
}

// ---------------------------------------------------------------------------------
// Offline walkthrough recording (--record DIR): the cinematic tour at a fixed 30 fps step,
// every frame saved as JPEG (encoded to MP4 by tools/blender/encode_video.py). The light
// moves from day to night while the camera leaves the house, showing the smooth phase
// transitions. 1.5 s of warm-up first (exposure and probes settle), then 16 segments x 5 s.
// ---------------------------------------------------------------------------------
void Application::stepRecording() {
    m_recordTime += 1.0 / 30.0;
    if (m_opt.garageTest) {   // --record DIR --garage: stepGarage drives the scene and ends the program
        if (m_recordFrame < 0 && m_recordTime >= 1.5) { std::filesystem::create_directories(m_opt.recordDir); m_recordFrame = 0; }
        return;
    }
    if (m_opt.mountainDrive) {   // --record DIR --mountain: Phase 8 film, out of the gate and up the mountain road
        // daylight (rain with --rain); chase camera, the driver's seat from 12 s to 24 s, then
        // the chase camera again for the arrival at the scenic plaza
        const double warmup = 1.5, length = 62.0;
        if (m_recordFrame < 0 && m_recordTime >= warmup && m_car.bound()) {
            std::filesystem::create_directories(m_opt.recordDir);
            m_villa.setPhase(m_scene, DayPhase::Day, 0.0f);
            m_renderer->resetExposure();
            m_animator.set("gate", true, true);
            enterCar();
            m_recordFrame = 0;
        }
        const double t = m_recordTime - warmup;
        if (m_recordFrame >= 0) {
            stepAutopilot();
            bool seat = t > 12.0 && t < 24.0;
            if (seat != m_car.cockpit()) m_car.toggleView();
        }
        if (t >= length) {
            LOG_INFO("recorded %d frames to %s", m_recordFrame, m_opt.recordDir.c_str());
            glutLeaveMainLoop();
        }
        return;
    }
    if (m_opt.benchmarkDrive) {   // --record DIR --drive: driving demo at sunset (gate remote, then a lap and a half)
        const double warmup = 1.5, length = 48.0;
        if (m_recordFrame < 0 && m_recordTime >= warmup && m_car.bound()) {
            std::filesystem::create_directories(m_opt.recordDir);
            m_villa.setPhase(m_scene, DayPhase::Sunset, 0.0f);
            m_renderer->resetExposure();
            enterCar();
            m_car.setLights(true);
            m_animator.set("gate", true);   // the remote: the gate slides open while the car waits
            m_recordFrame = 0;
        }
        const double t = m_recordTime - warmup;
        if (m_recordFrame >= 0 && t > 4.0) stepAutopilot();
        if (t >= length) {
            LOG_INFO("recorded %d frames to %s", m_recordFrame, m_opt.recordDir.c_str());
            glutLeaveMainLoop();
        }
        return;
    }
    // the tour runs 5 s per segment; the light turns to sunset as the camera leaves the house
    // (the roof terrace is filmed against the setting sun) and to blue hour over the coast
    const double warmup = 1.5, length = 5.0 * (static_cast<double>(m_villa.tourPath().size()) - 1.0);
    if (m_recordFrame < 0 && m_recordTime >= warmup) {
        std::filesystem::create_directories(m_opt.recordDir);
        startTour();
        m_recordFrame = 0;
    }
    const double t = m_recordTime - warmup;
    struct Cue { double at; DayPhase phase; float seconds; };
    for (const Cue& c : {Cue{0.50 * length, DayPhase::Sunset, 6.0f}, Cue{0.88 * length, DayPhase::BlueHour, 6.0f}})
        if (t >= c.at && t - 1.0 / 30.0 < c.at) m_villa.setPhase(m_scene, c.phase, c.seconds);
    if (t >= length) {
        LOG_INFO("recorded %d frames to %s", m_recordFrame, m_opt.recordDir.c_str());
        glutLeaveMainLoop();
    }
}

// ---------------------------------------------------------------------------------
// --garage (Phase 6): the manual garage workflow as a repeatable script. The car starts on
// the driveway facing the open garage, drives in and parks; the door closes and reopens
// with the car inside (the Phase 5 door lifted it); the car reverses until it straddles the
// door line and the door is closed on it (it must stop and reopen); then it reverses out.
// Logged: the car's displacement during each door cycle and the frame-to-frame smoothness
// of the rendered car and chase camera (RMS of the second difference of position, i.e. the
// visible judder; constant-velocity motion gives 0).
// ---------------------------------------------------------------------------------
void Application::Smooth::add(const glm::vec3& x) {
    if (n >= 2) {
        glm::vec3 a = x - 2.0f * p[1] + p[0];
        float m = glm::length(a);
        sum2 += static_cast<double>(m) * m;
        max = std::max(max, m);
        ++samples;
    }
    p[0] = p[1];
    p[1] = x;
    n = std::min(n + 1, 2);
}

// --edgetest (Phase 6 hotfix): the car is driven straight at 18 km/h off (and back onto)
// each edge of the paving, one physics step per frame, logging the body's height, vertical
// speed and acceleration, pitch / roll and wheel contact / suspension length, next to the
// height of the ground under each wheel. Summary per run: how far the body fell relative
// to the ground step, the peak vertical acceleration and the frames with a wheel in the air.
// Phase 10.1: full throttle from a standstill on the driveway, then on the mountain road
// (the third time braking to a stop and backing up),
// with every frame's motion written to logs/launch.csv (what the eye sees:
// speed, body pitch, camera distance and height) for judging how the car pulls away.
void Application::stepLaunch() {
    static int run = -1, n = 0;
    static double t0 = 0.0;
    static FILE* f = nullptr;
    if (!m_car.bound()) { glutLeaveMainLoop(); return; }
    if (run < 0) {
        if (++n < 60) return;
        f = std::fopen((paths::output("logs") + "launch.csv").c_str(), "w");
        if (!f) { LOG_ERROR("launch test: cannot write logs/launch.csv"); glutLeaveMainLoop(); return; }
        std::fprintf(f, "run,t,speed,dist,gear,rpm,slip,pitch_body,pitch_visual,y,cam_dist,cam_h,cam_pitch,fov,roll,side\n");
        n = 0;
        run = 0;
    }
    if (n == 0) {
        if (run >= 3) { std::fclose(f); glutLeaveMainLoop(); ++run; return; }
        glm::vec3 p(13.0f, 0.05f, -14.0f);
        float yaw = 180.0f;
        const auto& r = villa::mountainRoute();
        if (run >= 1) {   // the straightest 110 m of the mountain road, left lane
            float best = 1e9f;
            for (size_t i = 0; i < r.size(); i += 4) {
                size_t e = i;
                float len = 0.0f, off = 0.0f;
                while (e + 1 < r.size() && len < 110.0f) { len += glm::distance(r[e], r[e + 1]); ++e; }
                if (len < 110.0f) break;
                const glm::vec3 d = glm::normalize(r[e] - r[i]);
                for (size_t k = i; k <= e; ++k) off = std::max(off, std::abs((r[k].x - r[i].x) * d.z - (r[k].z - r[i].z) * d.x));
                if (off >= best) continue;
                best = off;
                p = r[i] + glm::vec3(d.z, 0.1f, -d.x) * glm::vec3(1.75f, 1.0f, 1.75f);
                yaw = glm::degrees(std::atan2(d.x, d.z));
            }
            LOG_INFO("launch test: mountain road at (%.1f, %.1f, %.1f), %.2f m off a straight line", p.x, p.y, p.z, best);
        }
        m_car.park(p, yaw);
        if (!m_driving) enterCar();
        m_car.resetCamera();
        t0 = m_time;
    }
    static double shown = 0.0;             // the time of the frame logged here: the last one drawn
    const double t = (n == 0 ? t0 : shown) - t0 - 2.0;   // 2 s to settle on the springs
    shown = m_time;
    // the third run pulls away, brakes to a stop and backs up
    m_car.setAutopilot(true, t < 0.0 ? 0.0f : run == 2 && t > 2.0 ? -1.0f : 1.0f, 0.0f, t < 0.0 ? 1.0f : 0.0f);
    static glm::vec3 p0;
    const VehicleState& s = m_car.vehicle();
    const glm::vec3 c = m_camera.position() - s.position, fw = s.rotation * glm::vec3(0, 0, 1);
    if (t < 0.0) p0 = s.position;
    float slip = 0.0f;
    for (float x : s.slip) slip = std::abs(x) > std::abs(slip) ? x : slip;
    if (t > -0.3)
        std::fprintf(f, "%d,%.4f,%.4f,%.4f,%d,%.0f,%.3f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.3f,%.5f,%.5f\n", run, t, s.speed, glm::length(s.position - p0), s.gear, s.rpm, slip,
                     glm::degrees(std::asin(std::clamp(-fw.y, -1.0f, 1.0f))), glm::degrees(m_car.bodyPitch()), s.position.y, -glm::dot(c, glm::normalize(glm::vec3(fw.x, 0, fw.z))), c.y,
                     glm::degrees(std::asin(std::clamp(m_camera.forward().y, -1.0f, 1.0f))), m_camera.fovDeg(),
                     glm::degrees(std::asin(std::clamp((s.rotation * glm::vec3(1, 0, 0)).y, -1.0f, 1.0f))), glm::dot(s.position - p0, glm::normalize(glm::vec3(fw.z, 0, -fw.x))));
    ++n;
    if (t > (run == 0 ? 2.0 : 7.0)) { n = 0; ++run; }
}

void Application::stepEdge(double) {
    if (!m_car.bound()) return;
    struct Run { const char* name; glm::vec3 start; float yaw; float distance; float speed = 5.0f; };
    static const Run runs[] = {
        {"forecourt north edge -> lawn (x 6)", {6.0f, 0.0f, -11.0f}, 180.0f, 8.0f},
        {"lawn -> forecourt north edge (x 6)", {6.0f, 0.0f, -19.0f}, 0.0f, 8.0f},
        {"driveway east edge -> verge (z -25)", {13.5f, 0.0f, -25.0f}, 90.0f, 6.0f},
        {"driveway west edge -> lawn (z -20)", {13.5f, 0.0f, -20.0f}, -90.0f, 7.0f},
        {"forecourt east edge -> lawn (z -9)", {12.0f, 0.0f, -9.0f}, 90.0f, 8.0f},
        {"driveway north end, along (x 13.5)", {13.5f, 0.0f, -16.0f}, 180.0f, 14.0f},
        // refinement pass: off road on the grass outside the road loop, at driving speeds
        {"off road east, northwards (x 48)", {48.0f, 0.0f, -40.0f}, 0.0f, 70.0f, 12.0f},
        {"off road west, southwards (x -52)", {-52.0f, 0.0f, 30.0f}, 180.0f, 70.0f, 12.0f},
        {"off road north of the gate, eastwards (z -62)", {-30.0f, 0.0f, -62.0f}, 90.0f, 60.0f, 12.0f},
        {"off road far east, northwards (x 95)", {95.0f, 0.0f, -60.0f}, 0.0f, 80.0f, 15.0f},
    };
    const int nRuns = static_cast<int>(sizeof(runs) / sizeof(runs[0]));
    static glm::vec3 lastV{0.0f};
    static float dist = 0.0f;
    static glm::vec3 lastP{0.0f};
    static float edgeFieldErr = 0.0f;   // largest |physics contact height - height function| on the terrain
    if (m_edgeRun < 0) {
        if (++m_edgeFrame < 60) return;   // let the world settle
        m_physics.setInterpolation(false);
        m_edgeRun = 0;
        m_edgeFrame = -1;
    }
    if (m_edgeRun >= nRuns) { glutLeaveMainLoop(); return; }
    const Run& r = runs[m_edgeRun];
    if (m_edgeFrame == -1) {
        float y0 = m_scene.terrainHeight ? m_scene.terrainHeight(r.start.x, r.start.z) : 0.0f;
        if (r.speed > 5.0f && m_scene.terrainHeight)   // off road, on slopes: just above the highest ground under the car
            for (float u : {-2.4f, 0.0f, 2.4f})
                for (float w : {-1.0f, 1.0f}) {
                    float sy = std::sin(glm::radians(r.yaw)), cy = std::cos(glm::radians(r.yaw));
                    y0 = std::max(y0, m_scene.terrainHeight(r.start.x + sy * u + cy * w, r.start.z + cy * u - sy * w) + 0.05f);
                }
        m_car.park({r.start.x, y0, r.start.z}, r.yaw);   // on the ground
        if (!m_driving) enterCar();
        m_car.setAutopilot(true, 0.0f, 0.0f, 1.0f);
        m_edge = EdgeStats{};
        edgeFieldErr = 0.0f;
        m_edgeFrame = 0;
        if (m_scene.terrainHeight) {   // the ground along the path: slope and curvature at 5 cm
            glm::vec2 d(std::sin(glm::radians(r.yaw)), std::cos(glm::radians(r.yaw)));   // yaw 0 drives +z, 90 drives +x
            float maxK = 0.0f, atK = 0.0f, maxS = 0.0f;
            const float hs = 0.05f;
            for (float t = hs; t < r.distance + 10.0f; t += hs) {
                auto H = [&](float u) { glm::vec2 q = glm::vec2(r.start.x, r.start.z) + d * u; return m_scene.terrainHeight(q.x, q.y); };
                float k = (H(t + hs) - 2.0f * H(t) + H(t - hs)) / (hs * hs);
                float sl = (H(t + hs) - H(t - hs)) / (2.0f * hs);
                if (std::abs(k) > maxK) { maxK = std::abs(k); atK = t; }
                maxS = std::max(maxS, std::abs(sl));
            }
            LOG_INFO("edge %d ground profile: max slope %.1f %%, max curvature %.2f 1/m at %.1f m", m_edgeRun, maxS * 100.0f, maxK, atK);
        }
        dist = 0.0f;
        return;
    }
    const VehicleState& s = m_car.vehicle();
    ++m_edgeFrame;
    if (m_edgeFrame < (r.speed > 5.0f ? 150 : 45)) { m_car.setAutopilot(true, 0.0f, 0.0f, 1.0f); lastP = s.position; lastV = s.velocity; m_edge.y0 = s.position.y; return; }   // settle on the springs
    float v = m_car.speed();
    float want = r.speed;
    float thr = dist < r.distance ? (v < want ? std::clamp(0.3f + (want - v) * 0.3f, 0.0f, 1.0f) : 0.0f) : 0.0f;
    if (dist >= r.distance) m_car.setAutopilot(true, 0.0f, 0.0f, 1.0f); else m_car.setAutopilot(true, thr, 0.0f);
    dist += glm::length(glm::vec2(s.position.x - lastP.x, s.position.z - lastP.z));
    lastP = s.position;
    glm::vec3 acc = (s.velocity - lastV) * 60.0f;
    lastV = s.velocity;
    glm::vec3 f = s.rotation * glm::vec3(0, 0, 1), rt = s.rotation * glm::vec3(1, 0, 0);
    float pitch = glm::degrees(std::asin(std::clamp(f.y, -1.0f, 1.0f))), roll = glm::degrees(std::asin(std::clamp(rt.y, -1.0f, 1.0f)));
    int air = 0;
    for (bool c : s.contact) air += c ? 0 : 1;
    m_edge.minVy = std::min(m_edge.minVy, s.velocity.y);
    m_edge.maxAcc = std::max(m_edge.maxAcc, std::abs(acc.y));
    m_edge.maxPitch = std::max(m_edge.maxPitch, std::abs(pitch));
    m_edge.maxRoll = std::max(m_edge.maxRoll, std::abs(roll));
    m_edge.minY = std::min(m_edge.minY, s.position.y);
    m_edge.maxY = std::max(m_edge.maxY, s.position.y);
    m_edge.airFrames += air > 0;
    for (int i = 0; i < 4 && m_scene.terrainHeight; ++i)   // physics ground vs the height function at the contact
        if (s.contact[i] && !s.paved[i]) edgeFieldErr = std::max(edgeFieldErr, std::abs(s.contactPoint[i].y - m_scene.terrainHeight(s.contactPoint[i].x, s.contactPoint[i].z)));
    if (m_edgeFrame % 3 == 0 || air > 0)
        LOG_INFO("edge %d f%3d pos (%.2f %.3f %.2f) v %.2f vy %+.2f ay %+6.1f pitch %+5.1f roll %+5.1f | susp %.3f %.3f %.3f %.3f | contact %d%d%d%d | ground %+.3f %+.3f %+.3f %+.3f | paved %d%d%d%d gear %d slip %.2f (long %.2f %.2f %.2f %.2f lat %.2f %.2f %.2f %.2f)",
                 m_edgeRun, m_edgeFrame, s.position.x, s.position.y, s.position.z, v, s.velocity.y, acc.y, pitch, roll,
                 s.suspension[0], s.suspension[1], s.suspension[2], s.suspension[3], s.contact[0], s.contact[1], s.contact[2], s.contact[3],
                 s.contactPoint[0].y, s.contactPoint[1].y, s.contactPoint[2].y, s.contactPoint[3].y,
                 s.paved[0], s.paved[1], s.paved[2], s.paved[3], s.gear, m_car.audioControl().slip,
                 s.slip[0], s.slip[1], s.slip[2], s.slip[3], s.lateralSlip[0], s.lateralSlip[1], s.lateralSlip[2], s.lateralSlip[3]);
    if (dist >= r.distance && std::abs(v) < 0.05f && m_edgeFrame > 120 || m_edgeFrame > 2400) {
        float g0 = m_scene.terrainHeight ? m_scene.terrainHeight(r.start.x, r.start.z) : 0.0f;
        LOG_INFO("edge result %d \"%s\": body y %.3f -> %.3f (min %.3f max %.3f), min vy %.2f m/s, peak |ay| %.1f m/s2, max pitch %.1f roll %.1f deg, frames with a wheel airborne %d (terrain at start %.3f), height field vs function %.1f mm",
                 m_edgeRun, r.name, m_edge.y0, s.position.y, m_edge.minY, m_edge.maxY, m_edge.minVy, m_edge.maxAcc, m_edge.maxPitch, m_edge.maxRoll, m_edge.airFrames, g0, edgeFieldErr * 1000.0f);
        ++m_edgeRun;
        m_edgeFrame = -1;
    }
}

void Application::stepGarage(double dt) {
    m_garageClock += dt;
    m_garagePhaseTime += dt;
    if (!m_car.bound()) return;
    auto phase = [&](int p, const char* what) {
        m_garagePhase = p;
        m_garagePhaseTime = 0.0;
        glm::vec3 c = m_car.position();
        LOG_INFO("garage %d: %s (car %.3f, %.3f, %.3f)", p, what, c.x, c.y, c.z);
    };
    const float laneX = 13.25f;
    glm::vec3 c = m_car.position();
    float v = m_car.speed();
    // steer along the garage axis (x = 13.25), towards a point 5 m ahead in the travel direction
    auto steerTo = [&](float dir) {
        glm::vec3 f3 = m_car.forward();
        glm::vec2 f = glm::normalize(glm::vec2(f3.x, f3.z)), p{c.x, c.z};
        glm::vec2 d = glm::normalize(glm::vec2(laneX, c.z + 5.0f * dir) - p);
        float ang = std::atan2(f.x * d.y - f.y * d.x, glm::dot(f, d));
        return std::clamp(ang * 2.0f, -1.0f, 1.0f) * (dir > 0.0f ? 1.0f : 0.0f);   // reversing: wheels straight
    };
    auto hold = [&]() { m_car.setAutopilot(true, 0.0f, 0.0f, 1.0f); };
    auto doorMoving = [&]() { Interactive* g = m_animator.find("garage"); return g && g->moving(); };
    auto track = [&](int slot) { m_garageMaxDisp[slot] = std::max(m_garageMaxDisp[slot], glm::length(c - m_garageRef)); };
    bool drivingPhase = m_garagePhase == 1 || m_garagePhase == 5 || m_garagePhase == 7;
    if (!drivingPhase) m_carSmooth.n = m_camSmooth.n = m_carVert.n = 0;   // no differences across a pause
    if (drivingPhase) {
        m_carSmooth.add(c);
        m_carVert.add(glm::vec3(0.0f, c.y, 0.0f));
        m_camSmooth.add(m_camera.position());
    }
    switch (m_garagePhase) {
        case 0:
            if (m_garageClock < 1.0) break;
            m_physics.setInterpolation(!m_opt.noInterp);
            m_car.park({laneX, 0.0f, -17.0f}, 0.0f);   // on the driveway, nose (+Z) towards the garage
            m_animator.set("garage", true, true);
            enterCar();
            m_car.setLights(true);
            phase(1, "drive in");
            break;
        case 1: {   // in at walking pace; stop with the car's centre at z = -2.6 (tail 1 m inside the door line)
            float stop = -2.6f - v * v / 6.0f;
            if (c.z < stop) m_car.setAutopilot(true, v < 2.2f ? 0.6f : v > 2.8f ? -1.0f : 0.0f, steerTo(1.0f));
            else hold();
            if (c.z > -3.5f && std::abs(v) < 0.04f && m_garagePhaseTime > 2.0) { hold(); phase(2, "parked inside"); }
            break;
        }
        case 2:
            hold();
            if (m_garagePhaseTime > 1.0) { m_garageRef = c; m_animator.set("garage", false); phase(3, "close the door"); }
            break;
        case 3:
            hold(); track(0);
            if (!doorMoving() && m_garagePhaseTime > 4.5) { m_animator.set("garage", true); phase(4, "reopen the door"); }
            break;
        case 4:
            hold(); track(1);
            if (!doorMoving() && m_garagePhaseTime > 4.5) phase(5, "reverse until the car straddles the door line");
            break;
        case 5: {   // reverse to z = -4.9: the tail 1.3 m out of the garage
            if (c.z > -4.9f + v * v / 6.0f) m_car.setAutopilot(true, v > -1.6f ? -1.0f : v < -2.2f ? 1.0f : 0.0f, 0.0f);
            else hold();
            if (c.z < -4.4f && std::abs(v) < 0.04f && m_garagePhaseTime > 2.0) {
                hold();
                m_garageRef = c;
                m_obstructions = 0;
                m_animator.set("garage", false);
                phase(6, "close the door on the car (must stop and reopen)");
            }
            break;
        }
        case 6:
            hold(); track(2);
            if (!doorMoving() && m_garagePhaseTime > 4.5) phase(7, "reverse out");
            break;
        case 7: {
            if (c.z > -16.0f + v * v / 6.0f) m_car.setAutopilot(true, v > -2.2f ? -1.0f : v < -2.8f ? 1.0f : 0.0f, 0.0f);
            else hold();
            if (c.z < -15.0f && std::abs(v) < 0.04f && m_garagePhaseTime > 2.0) { hold(); phase(8, "out and stopped"); }
            break;
        }
        case 8:
            if (m_garagePhaseTime < 1.0) { hold(); break; }
            {
                auto rms = [](const Smooth& s) { return s.samples ? 1000.0 * std::sqrt(s.sum2 / s.samples) : 0.0; };
                Interactive* g = m_animator.find("garage");
                LOG_INFO("garage result: car moved %.1f mm while the door closed, %.1f mm while it reopened, %.1f mm when it closed on the car",
                         m_garageMaxDisp[0] * 1000.0f, m_garageMaxDisp[1] * 1000.0f, m_garageMaxDisp[2] * 1000.0f);
                LOG_INFO("garage result: obstruction stops %d, door finally %s", m_obstructions, g && g->open() ? "open" : "closed");
                LOG_INFO("garage result: judder (RMS / max 2nd difference per frame) car %.2f / %.2f mm, vertical %.2f / %.2f mm, chase camera %.2f / %.2f mm (%s)",
                         rms(m_carSmooth), m_carSmooth.max * 1000.0f, rms(m_carVert), m_carVert.max * 1000.0f, rms(m_camSmooth), m_camSmooth.max * 1000.0f,
                         m_opt.noInterp ? "no interpolation" : "interpolated");
            }
            glutLeaveMainLoop();
            break;
        default: break;
    }
}

// Pure-pursuit autopilot for the driving benchmark: down the driveway, right onto the loop
// road (a rounded rectangle centred (0, 2), half-extents 31.5 x 48, corner radius 12 - the
// road's centre line in VillaWorld.cpp), then lap it clockwise seen from above. Steering
// = signed angle to a waypoint ~8 m ahead; throttle holds about 50 km/h.
void Application::stepAutopilot() {
    static std::vector<glm::vec2> path;
    static int loopStart = 0;
    static bool oneWay = false;
    if (path.empty() && m_opt.mountainDrive && !villa::mountainRoute().empty()) {
        // Phase 8: out of the gate, across the loop road and up the mountain road in the left lane
        // (Japan drives on the left) to the plaza at the top, where the car stops
        for (float z = -14.0f; z > -44.0f; z -= 4.0f) path.push_back({13.0f, z});
        const auto& r = villa::mountainRoute();
        for (size_t i = 0; i + 1 < r.size(); i += 4) {
            glm::vec2 t = glm::normalize(glm::vec2(r[i + 1].x - r[i].x, r[i + 1].z - r[i].z));
            glm::vec2 left{t.y, -t.x};
            path.push_back(glm::vec2(r[i].x, r[i].z) + left * 1.75f);
        }
        glm::vec2 e{r.back().x, r.back().z}, t = glm::normalize(e - glm::vec2(r[r.size() - 5].x, r[r.size() - 5].z));
        for (float d = 5.0f; d <= 15.0f; d += 5.0f) path.push_back(e + t * d);   // onto the plaza
        loopStart = static_cast<int>(path.size()) - 1;
        oneWay = true;
    }
    if (path.empty()) {
        for (float z = -14.0f; z > -40.0f; z -= 4.0f) path.push_back({13.0f, z});
        loopStart = static_cast<int>(path.size());
        const float hx = 31.5f, hz = 48.0f, r = 12.0f, cz = 2.0f;
        // north edge east-bound from the driveway, then the corners clockwise
        for (float x = 13.0f; x < hx - r; x += 4.0f) path.push_back({x, cz - hz});
        glm::vec2 cNE{hx - r, cz - hz + r}, cSE{hx - r, cz + hz - r}, cSW{-hx + r, cz + hz - r}, cNW{-hx + r, cz - hz + r};
        auto arc = [&](glm::vec2 c, float a0) {
            for (int i = 0; i < 6; ++i) { float a = a0 + glm::radians(15.0f * i); path.push_back(c + r * glm::vec2(std::cos(a), std::sin(a))); }
        };
        arc(cNE, glm::radians(-90.0f));
        for (float z = cNE.y; z < cSE.y; z += 4.0f) path.push_back({hx, z});
        arc(cSE, 0.0f);
        for (float x = cSE.x; x > cSW.x; x -= 4.0f) path.push_back({x, cz + hz});
        arc(cSW, glm::radians(90.0f));
        for (float z = cSW.y; z > cNW.y; z -= 4.0f) path.push_back({-hx, z});
        arc(cNW, glm::radians(180.0f));
        for (float x = cNW.x; x < 13.0f; x += 4.0f) path.push_back({x, cz - hz});
    }
    glm::vec3 p3 = m_car.position(), f3 = m_car.forward();
    glm::vec2 p{p3.x, p3.z}, f = glm::normalize(glm::vec2(f3.x, f3.z));
    auto next = [&](int i) { return i + 1 < static_cast<int>(path.size()) ? i + 1 : loopStart; };
    for (int guard = 0; guard < 8 && glm::length(path[m_autoWaypoint] - p) < 8.0f; ++guard) m_autoWaypoint = next(m_autoWaypoint);
    glm::vec2 d = glm::normalize(path[m_autoWaypoint] - p);
    float ang = std::atan2(f.x * d.y - f.y * d.x, glm::dot(f, d));
    float steer = std::clamp(ang * 2.0f, -1.0f, 1.0f);
    // speed for the bend ahead: heading change to the waypoints ~12 and ~20 m on
    float turn = std::abs(ang);
    int w = m_autoWaypoint;
    for (int k = 0; k < 5; ++k) {
        w = next(w);
        glm::vec2 dk = path[w] - p;
        if (glm::length(dk) < 1.0f) continue;
        dk = glm::normalize(dk);
        turn = std::max(turn, std::abs(std::atan2(f.x * dk.y - f.y * dk.x, glm::dot(f, dk))));
    }
    float v = m_car.speed(), want = glm::mix(14.0f, 4.5f, std::clamp(turn / 1.2f, 0.0f, 1.0f));
    float brakeGain = 0.0f;
    if (oneWay) {   // the mountain road: brisker on the open stretches, and a smooth stop on the plaza
        want = glm::mix(19.0f, 6.5f, std::clamp(turn / 0.9f, 0.0f, 1.0f));
        float toEnd = glm::length(path.back() - p);
        want = std::min(want, std::sqrt(2.0f * 2.5f * std::max(toEnd - 2.0f, 0.0f)));   // 2.5 m/s^2 to rest
        brakeGain = 0.3f;
    }
    // proportional throttle (the gearbox short-shifts on a light pedal), brake when well over
    float fwd = v < want ? std::clamp(0.25f + (want - v) * 0.3f, 0.0f, 1.0f) : v > want + 1.5f ? -1.0f : 0.0f;
    if (brakeGain > 0.0f && v > want + 0.3f) fwd = v > 0.5f ? -std::clamp(0.15f + (v - want) * brakeGain, 0.0f, 1.0f) : 0.0f;   // progressive braking
    if (brakeGain > 0.0f && want < 0.3f && v < 0.5f) fwd = 0.0f;
    m_car.setAutopilot(true, fwd, steer);
    static int frames = 0;
    if (++frames % 60 == 0) LOG_INFO("autopilot: car (%.1f, %.1f, %.1f) %.0f km/h gear %d %.0f rpm waypoint %d", p3.x, p3.y, p3.z, v * 3.6f, m_car.gear(), m_car.rpm(), m_autoWaypoint);
}

// ---------------------------------------------------------------------------------
// Benchmark: cinematic path, V-Sync off, statistics written as JSON + CSV
// ---------------------------------------------------------------------------------
void Application::stepBenchmark(double dt) {
    const double warmup = 3.0;
    if (m_benchTime == 0.0) {
        if (m_opt.benchmarkDrive && m_car.bound()) {   // drive out of the gate and lap the loop road
            m_animator.set("gate", true, true);
            enterCar();
            m_car.setLights(true);
            if (m_opt.benchmarkCockpit && !m_car.cockpit()) m_car.toggleView();   // Phase 8: from the driver's seat
        } else if (m_opt.benchmarkView >= 0 && m_opt.benchmarkView < static_cast<int>(m_scene.bookmarks.size())) {
            const CameraBookmark& b = m_scene.bookmarks[static_cast<size_t>(m_opt.benchmarkView)];
            m_camera.noclip = true;           // fixed view: profile one composition
            m_camera.flyTo(b, 0.05f);
        } else {
            startTour();
        }
        m_sys.sample();
    }
    m_benchTime += dt;
    if (m_opt.benchmarkDrive && m_driving) stepAutopilot();
    if (m_benchTime > warmup) {
        m_benchFrames.add(dt);
        m_benchGpu.push_back(m_renderer->gpuProfiler().results());
        m_benchSysTimer += dt;
        if (m_benchSysTimer >= 0.5) { m_benchSys.push_back(m_sys.sample()); m_benchSysTimer = 0.0; }
    }
    if (m_benchTime > warmup + m_opt.benchmarkSeconds) {
        writeBenchmark();
        glutLeaveMainLoop();
    }
}

void Application::writeBenchmark() {
    std::string dir = paths::output("benchmark");
    std::string base = dir + "benchmark_" + std::to_string(m_renderer->width()) + "x" + std::to_string(m_renderer->height()) + "_" + m_opt.benchmarkLabel;
    {
        std::ofstream csv(base + "_frames.csv");
        csv << "frame,ms,gpu_ms,shadow_ms,cpu_ms\n";
        const auto& s = m_benchFrames.samplesMs();
        for (size_t i = 0; i < s.size(); ++i) {
            double g = 0, sh = 0;
            if (i < m_benchGpu.size())
                for (auto& r : m_benchGpu[i]) { g += r.ms; if (r.name == "Shadows") sh = r.ms; }
            csv << i << "," << s[i] << "," << g << "," << sh << "," << (i < m_benchCpuMs.size() ? m_benchCpuMs[i] : 0.0) << "\n";
        }
    }
    std::map<std::string, std::pair<double, int>> gpu;
    for (auto& frame : m_benchGpu)
        for (auto& r : frame) { gpu[r.name].first += r.ms; gpu[r.name].second++; }
    double ram = 0, cpu = 0, vram = 0, vramTotal = 0;
    double ramMax = 0;
    for (auto& s : m_benchSys) {
        ram += s.processRamMB; cpu += s.processCpuPercent; vram += s.vramUsedMB; vramTotal = s.vramTotalMB;
        ramMax = std::max(ramMax, s.processRamMB);
    }
    double n = static_cast<double>(std::max<size_t>(1, m_benchSys.size()));
    std::ostringstream j;
    j.setf(std::ios::fixed);
    j.precision(3);
    j << "{\n";
    j << "  \"resolution\": [" << m_renderer->width() << ", " << m_renderer->height() << "],\n";
    j << "  \"label\": \"" << m_opt.benchmarkLabel << "\",\n";
    j << "  \"quality\": \"Ultra\",\n";
    j << "  \"taa\": " << (m_renderer->settings.taa ? "true" : "false") << ",\n";
    j << "  \"vsync\": false,\n";
    j << "  \"gpu\": \"" << reinterpret_cast<const char*>(glGetString(GL_RENDERER)) << "\",\n";
    j << "  \"seconds\": " << m_opt.benchmarkSeconds << ",\n";
    j << "  \"frames\": " << m_benchFrames.count() << ",\n";
    if (!m_benchCpuMs.empty()) {
        std::vector<double> c = m_benchCpuMs;
        std::sort(c.begin(), c.end());
        double sum = 0;
        for (double v : c) sum += v;
        j << "  \"cpu_frame_ms\": {\"avg\": " << sum / c.size() << ", \"p95\": " << c[c.size() * 95 / 100] << ", \"p99\": " << c[c.size() * 99 / 100] << "},\n";
    }
    j << "  \"avg_fps\": " << m_benchFrames.averageFps() << ",\n";
    j << "  \"one_percent_low_fps\": " << m_benchFrames.onePercentLowFps() << ",\n";
    j << "  \"frame_ms\": {\"avg\": " << m_benchFrames.averageMs() << ", \"min\": " << m_benchFrames.minMs()
      << ", \"p50\": " << m_benchFrames.percentileMs(0.5) << ", \"p95\": " << m_benchFrames.percentileMs(0.95)
      << ", \"p99\": " << m_benchFrames.percentileMs(0.99) << ", \"max\": " << m_benchFrames.maxMs() << "},\n";
    j << "  \"gpu_pass_ms_avg\": {";
    bool first = true;
    double gpuTotal = 0;
    for (auto& kv : gpu) {
        double avg = kv.second.first / std::max(1, kv.second.second);
        gpuTotal += avg;
        j << (first ? "" : ", ") << "\"" << kv.first << "\": " << avg;
        first = false;
    }
    j << "},\n";
    j << "  \"gpu_total_ms_avg\": " << gpuTotal << ",\n";
    j << "  \"process_ram_mb_avg\": " << ram / n << ",\n";
    j << "  \"process_ram_mb_max\": " << ramMax << ",\n";
    j << "  \"process_cpu_percent_avg\": " << cpu / n << ",\n";
    j << "  \"vram_used_mb_avg_all_processes\": " << vram / n << ",\n";
    j << "  \"vram_total_mb\": " << vramTotal << ",\n";
    j << "  \"draw_calls\": " << m_renderer->stats().drawCalls << ",\n";
    j << "  \"triangles_per_frame\": " << m_renderer->stats().triangles << ",\n";
    j << "  \"startup_seconds\": " << m_startupSeconds << ",\n";
    j << "  \"texture_gpu_mb_estimate\": " << m_renderer->textures().totalGpuBytes() / 1048576.0 << ",\n";
    j << "  \"gl_errors\": " << checkGLErrors("benchmark end") << ",\n";
    j << "  \"gl_debug_messages\": " << glDebugMessageCount() << ",\n";
    j << "  \"logged_errors\": " << logErrorCount() << "\n";
    j << "}\n";
    std::ofstream(base + ".json") << j.str();
    LOG_INFO("benchmark written: %s.json\n%s", base.c_str(), j.str().c_str());
}

} // namespace sv
