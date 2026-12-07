#pragma once
// Loads an equirectangular HDR environment (Radiance .hdr) and EXTRACTS THE SUN from it.
//
// A clear-sky HDRI stores the sun as a tiny disc of extremely bright pixels (here up to
// ~10^4 x the sky). For real-time rendering we want that energy as a directional light
// (so it casts shadow-mapped shadows) and NOT inside the ambient cube maps (where it
// would light every surface, even those in shadow). So at load time:
//   1. find all texels brighter than a threshold
//   2. integrate their excess radiance over solid angle -> sun irradiance E (RGB)
//      E = sum (L - L_clamped) * dOmega,  dOmega = (2pi/W)(pi/H) cos(latitude)
//   3. the luminance-weighted mean direction of those texels -> sun direction
// The cube-map conversion then clamps those texels to the threshold.
#include "render/GL.h"

#include <glm/glm.hpp>
#include <string>

namespace sv {

struct HdrEnvironment {
    GLuint equirect = 0;          // RGB16F, full resolution (background)
    int width = 0, height = 0;
    glm::vec3 sunDirection{0, 1, 0};   // in HDRI space (before yaw rotation)
    glm::vec3 sunIrradiance{0.0f};     // linear RGB
    float clampLuminance = 50.0f;
    float sunElevationDeg = 0.0f, sunAzimuthDeg = 0.0f;
    glm::vec3 averageSkyRadiance{0.0f};   // upper hemisphere average (after sun removal)
    double loadSeconds = 0.0;

    bool load(const std::string& path);
    void destroy();
};

} // namespace sv
