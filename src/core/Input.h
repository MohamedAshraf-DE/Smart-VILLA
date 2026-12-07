#pragma once
// Keyboard / mouse state collected from FreeGLUT callbacks.
// Held keys are polled every frame (movement); single presses are delivered to the
// Application as events (toggles), so a toggle never fires twice for one press.
#include <glm/vec2.hpp>

namespace sv {

struct Input {
    bool  keyDown[256]   = {};   // ASCII keys, stored lower-case
    bool  specialDown[512] = {}; // GLUT_KEY_* codes
    bool  mouseDown[3]   = {};   // left, middle, right
    glm::vec2 mousePos{0.0f};
    glm::vec2 mouseDelta{0.0f};  // accumulated since last frame (pixels)
    float wheel = 0.0f;          // accumulated wheel steps since last frame
    bool  shift = false, ctrl = false, alt = false;

    void endFrame() { mouseDelta = glm::vec2(0.0f); wheel = 0.0f; }
    bool key(char c) const { return keyDown[static_cast<unsigned char>(c)]; }
};

} // namespace sv
