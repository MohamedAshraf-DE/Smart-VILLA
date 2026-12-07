#include "render/Environment.h"

#include <algorithm>
#include <cmath>

#include "core/Log.h"
#include "core/Timer.h"

#include <cmath>
#include <glm/gtc/constants.hpp>
#include <stb_image.h>
#include <vector>

namespace sv {

bool HdrEnvironment::load(const std::string& path) {
    Timer t;
    stbi_set_flip_vertically_on_load(1);   // row 0 = bottom (latitude -90 deg)
    int w, h, n;
    float* data = stbi_loadf(path.c_str(), &w, &h, &n, 3);
    if (!data) {
        LOG_ERROR("cannot load HDRI %s: %s", path.c_str(), stbi_failure_reason());
        return false;
    }
    width = w; height = h;
    const float pi = glm::pi<float>();
    auto lum = [](const float* c) { return 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2]; };

    // Threshold: clearly above any sky / cloud value but far below the solar disc.
    float maxL = 0.0f;
    double skySum[3] = {0, 0, 0}, skyW = 0.0;
    for (int y = h / 2; y < h; ++y)
        for (int x = 0; x < w; ++x) maxL = std::max(maxL, lum(data + 3 * (static_cast<size_t>(y) * w + x)));
    clampLuminance = std::max(20.0f, std::min(maxL * 0.02f, 200.0f));

    glm::dvec3 sunE(0.0), dirSum(0.0);
    for (int y = 0; y < h; ++y) {
        float lat = ((y + 0.5f) / h - 0.5f) * pi;
        float dOmega = (2.0f * pi / w) * (pi / h) * std::cos(lat);
        for (int x = 0; x < w; ++x) {
            float* c = data + 3 * (static_cast<size_t>(y) * w + x);
            float L = lum(c);
            float lon = ((x + 0.5f) / w - 0.5f) * 2.0f * pi;
            glm::vec3 dir(std::cos(lat) * std::cos(lon), std::sin(lat), std::cos(lat) * std::sin(lon));
            if (L > clampLuminance) {
                float k = 1.0f - clampLuminance / L;          // fraction of this texel that is "sun"
                glm::dvec3 excess(c[0] * k, c[1] * k, c[2] * k);
                sunE += excess * static_cast<double>(dOmega);
                dirSum += glm::dvec3(dir) * static_cast<double>((L - clampLuminance) * dOmega);
                // NOTE: the texel itself is clamped on the GPU (equirect_to_cube.frag), the CPU
                // copy keeps the original values so the visible sky still shows the sun.
            } else if (lat > 0.0f) {
                for (int i = 0; i < 3; ++i) skySum[i] += c[i] * dOmega;
                skyW += dOmega;
            }
        }
    }
    sunIrradiance = glm::vec3(sunE);
    if (glm::length(dirSum) > 0.0) sunDirection = glm::normalize(glm::vec3(dirSum));
    if (skyW > 0) averageSkyRadiance = glm::vec3(skySum[0] / skyW, skySum[1] / skyW, skySum[2] / skyW);
    sunElevationDeg = glm::degrees(std::asin(sunDirection.y));
    sunAzimuthDeg = glm::degrees(std::atan2(sunDirection.z, sunDirection.x));

    // Upload as half float (half the memory of RGB32F). Half floats stop at 65504: the sun
    // core of a real HDRI is brighter than that (this one peaks near 150000) and would turn
    // into +Inf, and Inf * 0 = NaN later in the IBL convolution. The sun's energy was already
    // extracted above from the full-precision data, so clamping the texels loses nothing.
    const float kHalfMax = 60000.0f;
    for (size_t i = 0, count = static_cast<size_t>(w) * h * 3; i < count; ++i)
        data[i] = std::isfinite(data[i]) ? std::clamp(data[i], 0.0f, kHalfMax) : 0.0f;
    glCreateTextures(GL_TEXTURE_2D, 1, &equirect);
    glTextureStorage2D(equirect, 1, GL_RGB16F, w, h);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTextureSubImage2D(equirect, 0, 0, 0, w, h, GL_RGB, GL_FLOAT, data);
    glTextureParameteri(equirect, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTextureParameteri(equirect, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTextureParameteri(equirect, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTextureParameteri(equirect, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    stbi_image_free(data);

    loadSeconds = t.elapsed();
    LOG_INFO("HDRI %dx%d loaded in %.2f s: max luminance %.0f, sun threshold %.1f", w, h, loadSeconds, maxL, clampLuminance);
    LOG_INFO("  extracted sun: elevation %.1f deg, azimuth %.1f deg, irradiance (%.2f %.2f %.2f), sky avg radiance (%.3f %.3f %.3f)",
             sunElevationDeg, sunAzimuthDeg, sunIrradiance.r, sunIrradiance.g, sunIrradiance.b,
             averageSkyRadiance.r, averageSkyRadiance.g, averageSkyRadiance.b);
    return true;
}

void HdrEnvironment::destroy() {
    if (equirect) glDeleteTextures(1, &equirect);
    equirect = 0;
}

} // namespace sv
