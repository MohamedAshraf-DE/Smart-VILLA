#include "core/Application.h"

#include "core/Log.h"
#include "core/Paths.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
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
void Application::sKeyDown(unsigned char k, int, int) {
    if (!g_app) return;
    k = normaliseKey(k);
    bool wasDown = g_app->m_in.keyDown[k];
    g_app->m_in.keyDown[k] = true;
    if (!wasDown) g_app->onKey(k);
}
void Application::sKeyUp(unsigned char k, int, int) {
    if (!g_app) return;
    g_app->m_in.keyDown[normaliseKey(k)] = false;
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
    if (b == 0 && state == GLUT_DOWN && g_app->m_camera.mode() == Camera::Mode::FirstPerson && g_app->m_hover >= 0)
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
    glutCreateWindow("Smart Villa - OpenGL living room prototype");
    if (m_opt.fullscreen) glutFullScreen();

    if (!initGL()) return 1;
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
    if (!m_overlay->init(std::max(16.0f, m_winH / 52.0f))) LOG_WARN("overlay unavailable");
    if (!initScene()) return 1;

    setVSync(m_opt.benchmarkSeconds > 0.0 ? false : m_opt.vsync);
    if (m_opt.capture) buildCaptureScript();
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
    if (!m_room.build(m_scene, m_animator, m_renderer->textures())) return false;
    if (!m_renderer->loadEnvironment(m_scene)) return false;
    m_room.applyTimeOfDay(m_scene, m_timeOfDay);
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
    if (m_haveMouse && (m_in.mouseDown[0] || m_in.mouseDown[2])) {
        bool look = m_camera.mode() == Camera::Mode::Orbit || m_in.mouseDown[2];
        if (look) m_in.mouseDelta += glm::vec2(x - m_lastMouseX, y - m_lastMouseY);
    }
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
    Interactive& it = m_animator.items()[m_hover];
    if (it.key == "curtainL" || it.key == "curtainR") {
        bool open = !it.open();
        m_animator.set("curtainL", open);
        m_animator.set("curtainR", open);
        toast(open ? "Curtains: opening" : "Curtains: closing");
        return;
    }
    m_animator.toggle(it.key);
    toast(it.name + (it.open() ? ": opening" : ": closing"));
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
        case '1': m_animator.toggle("door"); toast("Hallway door"); break;
        case '2': m_animator.toggle("slider"); toast("Sliding glass door"); break;
        case '3': {
            bool open = !m_animator.find("curtainL")->open();
            m_animator.set("curtainL", open); m_animator.set("curtainR", open);
            toast(open ? "Curtains: opening" : "Curtains: closing");
            break;
        }
        case 'l': m_scene.toggleGroup(m_room.groupInterior); toast(std::string("Interior lights: ") + onoff(m_scene.groups[m_room.groupInterior].on)); break;
        case 'f': m_scene.toggleGroup(m_room.groupFireplace); toast(std::string("Fireplace: ") + onoff(m_scene.groups[m_room.groupFireplace].on)); break;
        case 'k':
            m_timeOfDay = static_cast<TimeOfDay>((static_cast<int>(m_timeOfDay) + 1) % static_cast<int>(TimeOfDay::Count));
            m_room.applyTimeOfDay(m_scene, m_timeOfDay);
            toast(std::string("Time of day: ") + timeOfDayName(m_timeOfDay));
            break;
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
        case 'v':
            m_bookmark = (m_bookmark + 1) % static_cast<int>(m_scene.bookmarks.size());
            m_camera.flyTo(m_scene.bookmarks[m_bookmark]);
            toast("View: " + m_scene.bookmarks[m_bookmark].name);
            break;
        case 'b':
            if (m_camera.cinematicActive()) { m_camera.setMode(Camera::Mode::FirstPerson); toast("Cinematic tour: off"); }
            else { m_camera.startCinematic(m_scene.bookmarks, 7.0f, true); toast("Cinematic tour: on (B to stop)"); }
            break;
        case 'g':
            s.debugView = static_cast<DebugView>((static_cast<int>(s.debugView) + 1) % static_cast<int>(DebugView::Count));
            toast(std::string("Debug view: ") + debugViewName(s.debugView));
            break;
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

    m_camera.update(m_in, dt, m_scene.colliders);
    m_animator.update(dt, m_scene);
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
    m_time += dt;

    if (m_opt.benchmarkSeconds > 0.0) stepBenchmark(dt);
    update(static_cast<float>(dt));

    m_renderer->render(m_scene, m_camera, static_cast<float>(dt), static_cast<float>(m_time));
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
    if (!m_showHelp) o.text(pad, Hh - lh - pad, "H  controls", dim);

    // crosshair while mouse-look is captured
    if (m_mouseCaptured) o.rect(W * 0.5f - 2, Hh * 0.5f - 2, 4, 4, glm::vec4(1, 1, 1, 0.6f));

    // interaction prompt
    if (m_hover >= 0) {
        const Interactive& it = m_animator.items()[m_hover];
        std::string verb = it.open() ? "Close " : "Open ";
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
        static const char* lines[][2] = {
            {"W A S D", "walk   (Shift run, Ctrl slow)"}, {"Right mouse drag", "look around"},
            {"M", "capture mouse for mouse-look"}, {"Tab", "first person / orbit camera"},
            {"N", "free fly (Space up, C down)"}, {"V / B", "next viewpoint / cinematic tour"},
            {"E or click", "use door, sliding door, curtains"}, {"1  2  3", "door / sliding glass / curtains"},
            {"L / F", "interior lights / fireplace"}, {"K", "time of day: day, blue hour, night"},
            {"F2", "performance statistics"}, {"F3 F4 F5", "shadows / SSAO / image-based light"},
            {"F6 F7 F8", "interior probes / bloom / normal maps"}, {"F9 F10", "tone mapper / MSAA"},
            {"G", "debug views"}, {"X  + -", "auto exposure / exposure compensation"},
            {"R  F12", "reload shaders / screenshot"}, {"F11  Esc", "fullscreen / quit"}};
        const int n = sizeof(lines) / sizeof(lines[0]);
        float colW = 0;
        for (auto& l : lines) colW = std::max(colW, o.measure(l[0]));
        float w = colW + lh * 1.2f + o.measure("e or click  use door, sliding door, curtains") + 2 * pad;
        float h = (n + 1.6f) * lh + 2 * pad;
        float x = pad * 2, y = Hh - h - pad * 2;
        o.rect(x, y, w, h, panel);
        o.text(x + pad, y + pad, "Smart Villa  -  living room prototype", accent);
        for (int i = 0; i < n; ++i) {
            float ly = y + pad + (i + 1.4f) * lh;
            o.text(x + pad, ly, lines[i][0], accent);
            o.text(x + pad + colW + lh * 1.2f, ly, lines[i][1], text);
        }
    }

    if (m_showStats) {
        const RenderSettings& s = m_renderer->settings;
        const RenderStats& st = m_renderer->stats();
        std::vector<std::string> L;
        char b[256];
        snprintf(b, sizeof(b), "%.0f FPS   %.2f ms   (V-Sync %s)", m_shownFps, m_shownMs, m_opt.vsync ? "on" : "off"); L.push_back(b);
        snprintf(b, sizeof(b), "GPU %.2f ms   %d draws   %.2f M tris   %d culled", m_renderer->gpuProfiler().totalMs(),
                 st.drawCalls, st.triangles / 1e6, st.culled); L.push_back(b);
        for (auto& r : m_renderer->gpuProfiler().results()) {
            snprintf(b, sizeof(b), "   %-16s %6.2f ms", r.name.c_str(), r.ms);
            L.push_back(b);
        }
        snprintf(b, sizeof(b), "RAM %.0f MB   CPU %.0f %%   VRAM %.0f / %.0f MB", m_sysSnap.processRamMB, m_sysSnap.processCpuPercent,
                 m_sysSnap.vramUsedMB, m_sysSnap.vramTotalMB); L.push_back(b);
        snprintf(b, sizeof(b), "%dx%d   %s   %s", m_renderer->width(), m_renderer->height(), m_camera.modeName(), timeOfDayName(m_timeOfDay)); L.push_back(b);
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
    m_animator.set("door", false, true);
    m_animator.set("slider", false, true);
    m_animator.set("curtainL", true, true);
    m_animator.set("curtainR", true, true);
}

void Application::buildCaptureScript() {
    auto view = [this](int i) {
        const CameraBookmark& b = m_scene.bookmarks[i];
        m_camera.setMode(Camera::Mode::FirstPerson);
        m_camera.noclip = true;
        m_camera.setPose(b.position, b.yawDeg, b.pitchDeg);
        m_camera.flyTo(b, 0.001f);
    };
    auto tod = [this](TimeOfDay t) {
        m_timeOfDay = t;
        m_room.applyTimeOfDay(m_scene, t);
        for (LightGroup& g : m_scene.groups) g.level = g.on ? 1.0f : 0.0f;
    };
    auto lockExposure = [this]() {   // comparisons use the exposure of the reference frame
        m_renderer->settings.autoExposure = false;
        m_renderer->settings.manualExposure = m_lockedExposure;
    };
    auto add = [this](const std::string& f, std::function<void()> setup, int frames = 14) {
        m_shots.push_back({f, std::move(setup), frames});
    };
    auto RS = [this]() -> RenderSettings& { return m_renderer->settings; };

    // --- final-quality views
    add("01_hero_day", [=] { resetDefaults(); tod(TimeOfDay::Day); view(0); m_renderer->resetExposure(); }, 30);
    add("__lock_hero", [=] { m_lockedExposure = m_renderer->currentExposure(); }, 1);
    add("02_fireplace_day", [=] { resetDefaults(); view(1); m_renderer->resetExposure(); }, 30);
    add("03_garden_view_day", [=] { resetDefaults(); view(2); m_renderer->resetExposure(); }, 30);
    add("04_slat_wall_day", [=] { resetDefaults(); view(3); m_renderer->resetExposure(); }, 30);
    add("05_terrace_exterior_day", [=] { resetDefaults(); view(4); m_renderer->resetExposure(); }, 30);
    add("06_door_and_slider_open", [=] { resetDefaults(); view(5); m_animator.set("door", true, true); m_animator.set("slider", true, true); m_scene.probesDirty = true; m_renderer->resetExposure(); }, 30);
    add("07_curtains_closed", [=] { resetDefaults(); view(2); m_animator.set("curtainL", false, true); m_animator.set("curtainR", false, true); m_scene.probesDirty = true; m_renderer->resetExposure(); }, 30);
    add("08_hero_blue_hour", [=] { resetDefaults(); tod(TimeOfDay::Evening); view(0); m_renderer->resetExposure(); }, 30);
    add("09_fireplace_blue_hour", [=] { resetDefaults(); view(1); m_renderer->resetExposure(); }, 30);
    add("10_terrace_blue_hour", [=] { resetDefaults(); view(4); m_renderer->resetExposure(); }, 30);
    add("12_ui_help_and_stats", [=] { resetDefaults(); tod(TimeOfDay::Day); view(3); m_renderer->resetExposure();
                                      m_captureOverlay = m_showHelp = m_showStats = true; }, 40);
    add("11_hero_night", [=] { resetDefaults(); tod(TimeOfDay::Night); view(0); m_renderer->resetExposure(); }, 30);

    // --- feature comparisons: same view, same (locked) exposure, one feature removed
    add("c00_reference", [=] { resetDefaults(); tod(TimeOfDay::Day); view(0); lockExposure(); }, 20);
    add("c01_no_shadows", [=] { resetDefaults(); view(0); lockExposure(); RS().shadows = false; m_scene.probesDirty = true; }, 20);
    add("c02_no_ibl_flat_ambient", [=] { resetDefaults(); view(0); lockExposure(); RS().shadows = true; RS().ibl = false; m_scene.probesDirty = true; }, 20);
    add("c03_no_interior_probes", [=] { resetDefaults(); view(0); lockExposure(); RS().probes = false; }, 20);
    add("c04_no_ssao", [=] { resetDefaults(); view(0); lockExposure(); RS().ssao = false; }, 20);
    add("c05_no_normal_maps", [=] { resetDefaults(); view(0); lockExposure(); RS().normalMaps = false; }, 20);
    add("c06_no_bloom", [=] { resetDefaults(); view(0); lockExposure(); RS().bloom = false; }, 20);
    add("c07_no_msaa", [=] { resetDefaults(); view(0); lockExposure(); RS().msaa = false; }, 20);
    add("c08_tonemap_none", [=] { resetDefaults(); view(0); lockExposure(); RS().toneMapper = ToneMapper::None; }, 20);
    add("c09_tonemap_aces", [=] { resetDefaults(); view(0); lockExposure(); RS().toneMapper = ToneMapper::ACES; }, 20);
    add("c10_no_specular", [=] { resetDefaults(); view(0); lockExposure(); RS().specular = false; }, 20);
    add("c11_all_off_baseline", [=] {
        resetDefaults(); view(0); lockExposure();
        RS().shadows = RS().ssao = RS().ibl = RS().normalMaps = RS().bloom = RS().msaa = false;
        RS().toneMapper = ToneMapper::None;
        m_scene.probesDirty = true;
    }, 20);
    // --- debug views (validation of intermediate buffers)
    add("d01_base_colour", [=] { resetDefaults(); view(0); m_scene.probesDirty = true; RS().debugView = DebugView::Albedo; }, 16);
    add("d02_normals", [=] { resetDefaults(); view(0); RS().debugView = DebugView::Normals; }, 8);
    add("d03_roughness", [=] { resetDefaults(); view(0); RS().debugView = DebugView::Roughness; }, 8);
    add("d04_ambient_occlusion", [=] { resetDefaults(); view(0); RS().debugView = DebugView::AmbientOcclusion; }, 8);
    add("d05_sun_shadow", [=] { resetDefaults(); view(0); RS().debugView = DebugView::ShadowFactor; }, 8);
    add("d06_direct_only", [=] { resetDefaults(); view(0); lockExposure(); RS().debugView = DebugView::DirectOnly; }, 8);
    add("d07_indirect_only", [=] { resetDefaults(); view(0); RS().debugView = DebugView::IndirectOnly; }, 8);
    add("__done", [=] { writeValidationReport(); glutLeaveMainLoop(); }, 1);
}

void Application::stepCapture() {
    if (m_shotIndex >= m_shots.size()) return;
    Shot& s = m_shots[m_shotIndex];
    if (m_shotFrame == 0 && s.setup) s.setup();
    if (++m_shotFrame >= s.frames) {
        if (s.file.rfind("__", 0) != 0) m_renderer->saveScreenshot(paths::output("screenshots") + s.file + ".png");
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
// Benchmark: cinematic path, V-Sync off, statistics written as JSON + CSV
// ---------------------------------------------------------------------------------
void Application::stepBenchmark(double dt) {
    const double warmup = 3.0;
    if (m_benchTime == 0.0) {
        m_camera.startCinematic(m_scene.bookmarks, 6.0f, true);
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
