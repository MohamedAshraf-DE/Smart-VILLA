#pragma once
// Light sources. Units are relative radiometric units consistent with the HDRI:
// the sun is expressed as irradiance (light arriving on a surface facing it) and
// local lights as radiant intensity, which falls off with 1/d^2.
#include <glm/glm.hpp>
#include <string>

namespace sv {

struct DirectionalLight {
    glm::vec3 direction{0.0f, 1.0f, 0.0f};   // unit vector pointing TOWARDS the sun
    glm::vec3 color{1.0f};                   // linear RGB irradiance
    float     intensity = 1.0f;
    bool      enabled = true;
    float     angularRadius = 0.00465f;      // real sun: 0.265 deg -> soft shadow penumbra (PCSS)
};

// Point light; becomes a spot light when cosOuter > -1.
struct LocalLight {
    std::string name;
    glm::vec3 position{0.0f};
    glm::vec3 color{1.0f};
    float     intensity = 1.0f;
    float     range = 8.0f;                  // smooth cut-off distance (keeps the light count per pixel bounded)
    glm::vec3 direction{0.0f, -1.0f, 0.0f};  // spot axis
    float     cosInner = -2.0f, cosOuter = -2.0f;
    int       group = 0;                     // switchable group (downlights, pendant, fireplace ...)
    float     flicker = 0.0f;                // 0..1 animated intensity noise (fireplace)
    bool      castShadow = false;            // spot lights: shadow map tile in the atlas
    bool      contactShadow = false;         // short screen-space shadow ray (grounds nearby objects)
    float     sourceRadius = 0.02f;          // physical emitter size (m): widens tiny highlights
    // Phase 8: > 0 gives a spot the vertical profile of a low-beam headlamp: brightest along
    // the axis (just below the horizon), falling steeply towards the near ground, cut off above
    float     beamProfile = 0.0f;
};

// Colour temperature (Kelvin) -> linear RGB, normalised so max channel = 1.
// Approximation of the Planckian locus (Tanner Helland), converted to linear.
glm::vec3 kelvinToRGB(float kelvin);

} // namespace sv
