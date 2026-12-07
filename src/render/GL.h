#pragma once
// Single include point for OpenGL. GLEW must come before any other GL header.
#include <GL/glew.h>
#include <GL/freeglut.h>

namespace sv {
// Installs the KHR_debug message callback (only when the context has GL_CONTEXT_FLAG_DEBUG_BIT)
// and returns true if it was installed.
bool installGLDebugOutput();
// Polls glGetError until clear; logs each error with the given label. Returns the number of errors.
int  checkGLErrors(const char* label);
int  glDebugMessageCount();   // number of high/medium severity messages reported by the driver
}
