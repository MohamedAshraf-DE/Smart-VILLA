#include "core/Application.h"

#include "core/Log.h"
#include "core/Paths.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <windows.h>

namespace sv {

static Application* g_app = nullptr;

// ---------------------------------------------------------------------------------
// GLUT callback trampolines
// ---------------------------------------------------------------------------------
void Application::sDisplay() { if (g_app) g_app->frame(); }
void Application::sIdle() { glutPostRedisplay(); }
void Application::sReshape(int w, int h) {
    if (!g_app) return;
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
    if (b == 0 && state == GLUT_UP && !g_app->m_leftDragged && g_app->m_camera.mode() == Camera::Mode::FirstPerson &&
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
    glutCreateWindow("Smart Villa - OpenGL");
    if (m_opt.fullscreen) glutFullScreen();

    if (!initGL()) return 1;
    Win32Keyboard::install();
    m_winW = glutGet(GLUT_WINDOW_WIDTH);
    m_winH = glutGet(GLUT_WINDOW_HEIGHT);

    glutDisplayFunc(sDisplay);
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

    m_renderer = std::make_unique<Renderer>();
    if (!m_renderer->init(m_winW, m_winH)) { LOG_ERROR("renderer init failed"); return 1; }
    m_overlay = std::make_unique<TextOverlay>();
    if (!m_overlay->init(std::max(17.0f, m_winH / 46.0f))) LOG_WARN("overlay unavailable");
    if (!initScene()) return 1;

    if (m_opt.quality >= 0) applyQualityPreset(m_renderer->settings, static_cast<QualityPreset>(std::clamp(m_opt.quality, 0, 3)));
    setVSync(m_opt.benchmarkSeconds > 0.0 ? false : m_opt.vsync);
    if (m_opt.capture) buildCaptureScript();
    // Interactive sessions open with the controls panel (H / F1 hides it); automated runs never show it.
    m_showHelp = !m_opt.capture && m_opt.benchmarkSeconds <= 0.0 && m_opt.recordDir.empty();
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

bool Application::initScene() {
    if (!m_villa.build(m_scene, m_animator, m_renderer->textures())) return false;
    m_villa.setPhase(m_scene, DayPhase::Day, 0.0f);
    if (!m_renderer->loadEnvironment(m_scene)) return false;
    for (LightGroup& g : m_scene.groups) g.level = g.on ? 1.0f : 0.0f;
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

// Paired elements move together (both curtains, both dining sliders).
void Application::toggleInteractive(const std::string& key) {
    auto pair = [&](const char* a, const char* b, const char* label) {
        Interactive* it = m_animator.find(a);
        if (!it) return;
        bool open = !it->open();
        m_animator.set(a, open);
        m_animator.set(b, open);
        toast(std::string(label) + (open ? ": opening" : ": closing"));
    };
    if (key == "curtainL" || key == "curtainR") { pair("curtainL", "curtainR", "Bedroom curtains"); return; }
    if (key == "diningW" || key == "diningE") { pair("diningW", "diningE", "Dining sliding doors"); return; }
    Interactive* it = m_animator.find(key);
    if (!it) return;
    m_animator.toggle(key);
    if (key == "tv") toast(std::string("Television: ") + (it->open() ? "on" : "off"));
    else toast(it->name + (it->open() ? ": opening" : ": closing"));
}

// Cinematic walkthrough: opens the doors on the path first (entrance, dining sliders,
// balcony slider) so the camera never passes through closed glass.
void Application::startTour() {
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
    switch (k) {
        case 27:
            if (m_mouseCaptured) { m_mouseCaptured = false; glutSetCursor(GLUT_CURSOR_INHERIT); }
            else glutLeaveMainLoop();
            break;
        case 'h': m_showHelp = !m_showHelp; break;
        case 'e': interact(); break;
        case '1': toggleInteractive("entrance"); break;
        case '2': toggleInteractive("diningW"); break;
        case '3': toggleInteractive("curtainL"); break;
        case '4': toggleInteractive("garage"); break;
        case '5': toggleInteractive("masterSlider"); break;
        case '6': toggleInteractive("masterDoor"); break;
        case 't': toggleInteractive("tv"); break;
        case 'l': m_scene.toggleGroup(m_villa.groupInterior); toast(std::string("Interior lights: ") + onoff(m_scene.groups[m_villa.groupInterior].on)); break;
        case 'o': m_scene.toggleGroup(m_villa.groupExterior); toast(std::string("Exterior lights: ") + onoff(m_scene.groups[m_villa.groupExterior].on)); break;
        case 'p': m_scene.toggleGroup(m_villa.groupPool); toast(std::string("Pool lights: ") + onoff(m_scene.groups[m_villa.groupPool].on)); break;
        case 'f': m_scene.toggleGroup(m_villa.groupFireplace); toast(std::string("Fireplace: ") + onoff(m_scene.groups[m_villa.groupFireplace].on)); break;
        case 'k': {
            DayPhase next = static_cast<DayPhase>((static_cast<int>(m_villa.phase()) + 1) % static_cast<int>(DayPhase::Count));
            m_villa.setPhase(m_scene, next, 4.0f);
            toast(std::string("Time of day: ") + dayPhaseName(next));
            break;
        }
        case '\t':
            m_camera.setMode(m_camera.mode() == Camera::Mode::Orbit ? Camera::Mode::FirstPerson : Camera::Mode::Orbit);
            toast(std::string("Camera: ") + m_camera.modeName());
            break;
        case 'n': m_camera.noclip = !m_camera.noclip; toast(std::string("Free fly (no collision): ") + onoff(m_camera.noclip)); break;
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
        case 'q': {
            QualityPreset q = static_cast<QualityPreset>((static_cast<int>(s.quality) + 1) % 4);
            applyQualityPreset(s, q);
            toast(std::string("Quality: ") + qualityName(q));
            break;
        }
        case 'x': s.autoExposure = !s.autoExposure; if (!s.autoExposure) s.manualExposure = m_renderer->currentExposure(); toast(std::string("Auto exposure: ") + onoff(s.autoExposure)); break;
        case '=': case '+': s.exposureEV += 0.25f; toast("Exposure compensation " + std::to_string(s.exposureEV).substr(0, 5) + " EV"); break;
        case '-': s.exposureEV -= 0.25f; toast("Exposure compensation " + std::to_string(s.exposureEV).substr(0, 5) + " EV"); break;
        case 'r':
            toast(m_renderer->reloadShaders() ? "Shaders reloaded" : "Shader reload FAILED (see console)");
            m_scene.probesDirty = true;
            break;
        default: break;
    }
}

void Application::onSpecial(int k) {
    RenderSettings& s = m_renderer->settings;
    auto onoff = [](bool b) { return b ? "on" : "off"; };
    switch (k) {
        case GLUT_KEY_F1: m_showHelp = !m_showHelp; break;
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
    m_camera.update(m_in, dt, m_scene);
    m_animator.update(dt, m_scene);
    m_villa.update(m_scene, dt);
    m_scene.update(dt);

    // what interactive object is the camera looking at? (ray from the eye, 3.5 m reach)
    m_hover = m_camera.mode() == Camera::Mode::FirstPerson ? m_animator.pick(m_camera.position(), m_camera.forward(), 3.5f) : -1;
    m_in.endFrame();
}

void Application::frame() {
    if (!m_running) return;
    double dt = m_clock.tick();
    dt = std::min(dt, 0.1);   // avoid huge steps after a stall (window drag, breakpoint)
    if (m_opt.capture || m_opt.benchmarkSeconds > 0.0) dt = m_opt.capture ? 1.0 / 60.0 : dt;
    if (!m_opt.recordDir.empty()) dt = 1.0 / 30.0;   // offline video: fixed 30 fps time step
    m_time += dt;
    if (!m_opt.recordDir.empty()) stepRecording();

    if (m_opt.benchmarkSeconds > 0.0) stepBenchmark(dt);
    update(static_cast<float>(dt));

    m_renderer->render(m_scene, m_camera, static_cast<float>(dt), static_cast<float>(m_time));
    if (m_recordFrame >= 0) {
        char name[32];
        std::snprintf(name, sizeof(name), "f%05d.jpg", m_recordFrame++);
        m_renderer->saveScreenshot(m_opt.recordDir + "/" + name);
    }
    {
        GpuScope s(m_renderer->gpuProfiler(), "Overlay");
        m_renderer->beginOverlay();
        if (!m_opt.capture || m_captureOverlay) drawOverlay();
    }
    if (m_opt.capture) stepCapture();
    m_renderer->present();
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

void Application::drawOverlay() {
    TextOverlay& o = *m_overlay;
    const float W = static_cast<float>(m_renderer->width()), Hh = static_cast<float>(m_renderer->height());
    const float lh = o.lineHeight(), pad = lh * 0.6f;
    const glm::vec4 panel(0.02f, 0.02f, 0.025f, 0.55f), text(0.93f, 0.92f, 0.90f, 1.0f), dim(0.75f, 0.74f, 0.72f, 0.75f);
    const glm::vec4 accent(0.95f, 0.78f, 0.45f, 1.0f);
    o.begin(static_cast<int>(W), static_cast<int>(Hh));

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
        std::string verb = it.key == "tv" ? (it.open() ? "Switch off " : "Switch on ") : it.open() ? "Close " : "Open ";
        std::string msg = "E / click   " + verb + it.name;
        float w = o.measure(msg) + 2 * pad;
        o.rect((W - w) * 0.5f, Hh * 0.78f, w, lh + pad, panel);
        o.text((W - w) * 0.5f + pad, Hh * 0.78f + pad * 0.5f, msg, text);
    }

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
            {"USE", {{"E or click", "door / slider / garage / curtains / TV ahead"}, {"1 2 3", "entrance / dining sliders / curtains"},
                     {"4 5 6", "garage / balcony slider / bedroom door"}, {"T", "living-room TV on / off"}}},
            {"VIEWS", {{"V", "next viewpoint (12 rooms and views)"}, {"B", "cinematic tour (move to take over)"}}}};
        static const std::vector<Group> right = {
            {"LIGHT & TIME", {{"K", "afternoon > sunset > blue hour > night"}, {"L / O", "interior / exterior lights"},
                              {"P / F", "pool lights / fireplace"}, {"X  + -", "auto exposure / exposure EV"}}},
            {"RENDERING", {{"Q", "quality preset"}, {"F2", "performance statistics"}, {"F3 F4", "shadows / SSAO"},
                           {"F5 F6", "image light / interior probes"}, {"F7 F8", "bloom / normal maps"},
                           {"F9 F10", "tone mapper / MSAA"}, {"` then G", "developer debug views"}}},
            {"APP", {{"H or F1", "show / hide this panel"}, {"F11", "fullscreen"}, {"F12", "screenshot"},
                     {"R", "reload shaders"}, {"Esc", "quit"}}}};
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
                 st.probeFacesThisFrame, qualityName(s.quality)); L.push_back(b);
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
    o.end();
}

// ---------------------------------------------------------------------------------
// Scripted screenshots (real rendered frames, used for the report)
// ---------------------------------------------------------------------------------
void Application::resetDefaults() {
    RenderSettings fresh;
    fresh.manualExposure = m_renderer->settings.manualExposure;
    m_renderer->settings = fresh;
    m_captureOverlay = m_showHelp = m_showStats = false;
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

    // --- quick shots from the command line: --look "ex,ey,ez;tx,ty,tz;fov;phase;name"
    if (!m_opt.looks.empty()) {
        for (const std::string& spec : m_opt.looks) {
            std::vector<std::string> f;
            std::stringstream ss(spec);
            for (std::string part; std::getline(ss, part, ';');) f.push_back(part);
            if (f.size() < 5) { LOG_ERROR("--look needs 'ex,ey,ez;tx,ty,tz;fov;phase;name': %s", spec.c_str()); continue; }
            glm::vec3 e, t;
            std::sscanf(f[0].c_str(), "%f,%f,%f", &e.x, &e.y, &e.z);
            std::sscanf(f[1].c_str(), "%f,%f,%f", &t.x, &t.y, &t.z);
            glm::vec3 d = glm::normalize(t - e);
            CameraBookmark b{f[4], e, glm::degrees(std::atan2(d.x, -d.z)), glm::degrees(std::asin(d.y)), static_cast<float>(std::atof(f[2].c_str()))};
            DayPhase p = f[3] == "sunset" ? DayPhase::Sunset : f[3] == "bluehour" ? DayPhase::BlueHour : f[3] == "night" ? DayPhase::Night : DayPhase::Day;
            std::vector<std::string> open;   // optional 6th field: interactives to switch on / open ("tv,garage")
            if (f.size() > 5) { std::stringstream os(f[5]); for (std::string k; std::getline(os, k, ',');) open.push_back(k); }
            add(f[4], [=] {
                resetDefaults(); tod(p);
                for (const std::string& k : open) m_animator.set(k, true, true);
                m_camera.setMode(Camera::Mode::FirstPerson); m_camera.noclip = true;
                m_camera.setPose(b.position, b.yawDeg, b.pitchDeg); m_camera.flyTo(b, 0.001f);
                m_scene.probesDirty = true; m_renderer->resetExposure();
            }, 40);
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
        LOG_INFO("keytest %-16s cam (%.2f, %.2f, %.2f) %s%s | tv %s garage %s curtains %s | quality %s | %s | help %d | hover %s | window %dx%d | toast \"%s\"",
                 step.c_str(), p.x, p.y, p.z, m_camera.modeName(), m_camera.noclip ? " noclip" : "", on("tv"), on("garage"), on("curtainL"),
                 qualityName(m_renderer->settings.quality), dayPhaseName(m_villa.phase()), m_showHelp ? 1 : 0,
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
    step("k05_q_quality", [=] { sSpecialUp(GLUT_KEY_LEFT, 0, 0); press('q'); }, 10);
    step("k06_q_quality", [=] { press('q'); }, 10);
    step("k07_q_quality", [=] { press('q'); }, 10);
    step("k08_q_back_high", [=] { press('q'); }, 10);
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
    m_shots.push_back({"__done", [this] { writeValidationReport(); glutLeaveMainLoop(); }, 1});
}

void Application::stepCapture() {
    if (m_shotIndex >= m_shots.size()) return;
    Shot& s = m_shots[m_shotIndex];
    if (m_shotFrame == 0 && s.setup) s.setup();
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
    const double warmup = 1.5, length = 80.0;
    if (m_recordFrame < 0 && m_recordTime >= warmup) {
        std::filesystem::create_directories(m_opt.recordDir);
        startTour();
        m_recordFrame = 0;
    }
    const double t = m_recordTime - warmup;
    struct Cue { double at; DayPhase phase; float seconds; };
    for (const Cue& c : {Cue{44.0, DayPhase::Sunset, 6.0f}, Cue{60.0, DayPhase::BlueHour, 6.0f}, Cue{70.0, DayPhase::Night, 5.0f}})
        if (t >= c.at && t - 1.0 / 30.0 < c.at) m_villa.setPhase(m_scene, c.phase, c.seconds);
    if (t >= length) {
        LOG_INFO("recorded %d frames to %s", m_recordFrame, m_opt.recordDir.c_str());
        glutLeaveMainLoop();
    }
}

// ---------------------------------------------------------------------------------
// Benchmark: cinematic path, V-Sync off, statistics written as JSON + CSV
// ---------------------------------------------------------------------------------
void Application::stepBenchmark(double dt) {
    const double warmup = 3.0;
    if (m_benchTime == 0.0) {
        if (m_opt.benchmarkView >= 0 && m_opt.benchmarkView < static_cast<int>(m_scene.bookmarks.size())) {
            const CameraBookmark& b = m_scene.bookmarks[static_cast<size_t>(m_opt.benchmarkView)];
            m_camera.noclip = true;           // fixed view: profile one composition
            m_camera.flyTo(b, 0.05f);
        } else {
            startTour();
        }
        m_sys.sample();
    }
    m_benchTime += dt;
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
        csv << "frame,ms\n";
        const auto& s = m_benchFrames.samplesMs();
        for (size_t i = 0; i < s.size(); ++i) csv << i << "," << s[i] << "\n";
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
    j << "  \"quality\": \"" << qualityName(m_renderer->settings.quality) << "\",\n";
    j << "  \"vsync\": false,\n";
    j << "  \"gpu\": \"" << reinterpret_cast<const char*>(glGetString(GL_RENDERER)) << "\",\n";
    j << "  \"seconds\": " << m_opt.benchmarkSeconds << ",\n";
    j << "  \"frames\": " << m_benchFrames.count() << ",\n";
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
