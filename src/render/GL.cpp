#include "render/GL.h"
#include "core/Log.h"

namespace sv {

static int g_debugMessages = 0;

static void APIENTRY debugCallback(GLenum source, GLenum type, GLuint id, GLenum severity,
                                   GLsizei, const GLchar* message, const void*) {
    (void)source;
    if (severity == GL_DEBUG_SEVERITY_NOTIFICATION) return;
    // 131185: "buffer will use VIDEO memory" style NVIDIA info, 131218: shader recompile perf warning
    if (id == 131185 || id == 131218 || id == 131204) return;
    const char* t = type == GL_DEBUG_TYPE_ERROR ? "error" :
                    type == GL_DEBUG_TYPE_PERFORMANCE ? "performance" :
                    type == GL_DEBUG_TYPE_DEPRECATED_BEHAVIOR ? "deprecated" :
                    type == GL_DEBUG_TYPE_UNDEFINED_BEHAVIOR ? "undefined" : "other";
    if (severity == GL_DEBUG_SEVERITY_HIGH || type == GL_DEBUG_TYPE_ERROR) {
        ++g_debugMessages;
        LOG_ERROR("GL debug (%s, id %u): %s", t, id, message);
    } else {
        if (severity == GL_DEBUG_SEVERITY_MEDIUM) ++g_debugMessages;
        LOG_WARN("GL debug (%s, id %u): %s", t, id, message);
    }
}

bool installGLDebugOutput() {
    GLint flags = 0;
    glGetIntegerv(GL_CONTEXT_FLAGS, &flags);
    if (!(flags & GL_CONTEXT_FLAG_DEBUG_BIT)) return false;
    glEnable(GL_DEBUG_OUTPUT);
    glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);   // callback runs on the offending call -> useful stack traces
    glDebugMessageCallback(debugCallback, nullptr);
    glDebugMessageControl(GL_DONT_CARE, GL_DONT_CARE, GL_DONT_CARE, 0, nullptr, GL_TRUE);
    return true;
}

int checkGLErrors(const char* label) {
    int n = 0;
    for (GLenum e = glGetError(); e != GL_NO_ERROR; e = glGetError()) {
        LOG_ERROR("glGetError 0x%04X after %s", e, label);
        if (++n > 16) break;
    }
    return n;
}

int glDebugMessageCount() { return g_debugMessages; }

} // namespace sv
