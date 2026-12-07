#include "scene/Light.h"

#include <algorithm>
#include <cmath>

namespace sv {

glm::vec3 kelvinToRGB(float kelvin) {
    float t = std::clamp(kelvin, 1000.0f, 40000.0f) / 100.0f;
    float r, g, b;
    if (t <= 66.0f) {
        r = 255.0f;
        g = 99.4708025861f * std::log(t) - 161.1195681661f;
        b = t <= 19.0f ? 0.0f : 138.5177312231f * std::log(t - 10.0f) - 305.0447927307f;
    } else {
        r = 329.698727446f * std::pow(t - 60.0f, -0.1332047592f);
        g = 288.1221695283f * std::pow(t - 60.0f, -0.0755148492f);
        b = 255.0f;
    }
    glm::vec3 srgb = glm::clamp(glm::vec3(r, g, b) / 255.0f, 0.0f, 1.0f);
    // sRGB -> linear
    glm::vec3 lin;
    for (int i = 0; i < 3; ++i)
        lin[i] = srgb[i] <= 0.04045f ? srgb[i] / 12.92f : std::pow((srgb[i] + 0.055f) / 1.055f, 2.4f);
    float m = std::max(lin.r, std::max(lin.g, lin.b));
    return m > 0.0f ? lin / m : lin;
}

} // namespace sv
