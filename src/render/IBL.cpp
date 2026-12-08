#include "render/IBL.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "core/Log.h"
#include "render/Primitives.h"

#include <glm/gtc/matrix_transform.hpp>

namespace sv {

void EnvMaps::destroy() {
    if (irradiance) glDeleteTextures(1, &irradiance);
    if (prefiltered) glDeleteTextures(1, &prefiltered);
    irradiance = prefiltered = 0;
}

GLuint createCubeMap(int size, int mips, GLenum internalFormat) {
    GLuint tex;
    glCreateTextures(GL_TEXTURE_CUBE_MAP, 1, &tex);
    glTextureStorage2D(tex, mips, internalFormat, size, size);
    glTextureParameteri(tex, GL_TEXTURE_MIN_FILTER, mips > 1 ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
    glTextureParameteri(tex, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTextureParameteri(tex, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTextureParameteri(tex, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTextureParameteri(tex, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
    return tex;
}

IBL::~IBL() {
    if (m_fbo) glDeleteFramebuffers(1, &m_fbo);
    if (m_brdfLUT) glDeleteTextures(1, &m_brdfLUT);
    if (m_emptyVAO) glDeleteVertexArrays(1, &m_emptyVAO);
}

glm::mat4 IBL::faceView(int face, const glm::vec3& eye) {
    // Cube-map convention: each face looks down one axis with the "up" vector that
    // makes the rendered image match the cube-map texel layout (t axis points down).
    static const glm::vec3 dirs[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    static const glm::vec3 ups[6] = {{0, -1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}, {0, -1, 0}, {0, -1, 0}};
    return glm::lookAt(eye, eye + dirs[face], ups[face]);
}

glm::mat4 IBL::faceProjection(float nearZ, float farZ) {
    return glm::perspective(glm::radians(90.0f), 1.0f, nearZ, farZ);
}

bool IBL::reloadShaders() {
    bool ok = m_equirect.load("equirect_to_cube", "cube.vert", "equirect_to_cube.frag");
    ok &= m_irradiance.load("irradiance", "cube.vert", "irradiance.frag");
    ok &= m_prefilter.load("prefilter", "cube.vert", "prefilter.frag");
    ok &= m_brdf.load("brdf_lut", "fullscreen.vert", "brdf_lut.frag");
    return ok;
}

bool IBL::init() {
    if (!reloadShaders()) return false;
    m_cube = makeUnitCube();
    glCreateFramebuffers(1, &m_fbo);
    glCreateVertexArrays(1, &m_emptyVAO);

    // BRDF integration LUT (512x512 RG16F), computed once
    glCreateTextures(GL_TEXTURE_2D, 1, &m_brdfLUT);
    glTextureStorage2D(m_brdfLUT, 1, GL_RG16F, 512, 512);
    glTextureParameteri(m_brdfLUT, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTextureParameteri(m_brdfLUT, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTextureParameteri(m_brdfLUT, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTextureParameteri(m_brdfLUT, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindFramebuffer(GL_FRAMEBUFFER, m_fbo);
    glNamedFramebufferTexture(m_fbo, GL_COLOR_ATTACHMENT0, m_brdfLUT, 0);
    glViewport(0, 0, 512, 512);
    glDisable(GL_DEPTH_TEST);
    m_brdf.use();
    glBindVertexArray(m_emptyVAO);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (size_t bad = countNonFinite(m_brdfLUT, 0)) LOG_ERROR("BRDF LUT contains %zu non-finite values", bad);
    return true;
}

size_t IBL::countNonFinite(GLuint texture, int level) {
    GLint w = 0, h = 0, d = 0;
    glGetTextureLevelParameteriv(texture, level, GL_TEXTURE_WIDTH, &w);
    glGetTextureLevelParameteriv(texture, level, GL_TEXTURE_HEIGHT, &h);
    glGetTextureLevelParameteriv(texture, level, GL_TEXTURE_DEPTH, &d);
    GLint target = 0;
    glGetTextureParameteriv(texture, GL_TEXTURE_TARGET, &target);
    if (target == GL_TEXTURE_CUBE_MAP) d = 6;   // DSA reads all six faces as layers
    size_t n = static_cast<size_t>(w) * h * std::max(1, d) * 4;
    std::vector<float> data(n);
    glGetTextureImage(texture, level, GL_RGBA, GL_FLOAT, static_cast<GLsizei>(n * sizeof(float)), data.data());
    size_t bad = 0;
    for (float v : data) bad += std::isfinite(v) ? 0 : 1;
    return bad;
}

void IBL::renderCube(Shader& s, GLuint targetCube, int size, int mip, int layerBase) {
    glm::mat4 proj = faceProjection(0.1f, 10.0f);
    glViewport(0, 0, size, size);
    for (int face = 0; face < 6; ++face) {
        glNamedFramebufferTextureLayer(m_fbo, GL_COLOR_ATTACHMENT0, targetCube, mip, layerBase + face);
        s.set("uCubeViewProj", proj * faceView(face, glm::vec3(0.0f)));
        m_cube->draw();
    }
}

GLuint IBL::equirectToCube(GLuint equirect, int size, float yaw, float clampLuminance) {
    int mips = 1 + static_cast<int>(std::floor(std::log2(size)));
    GLuint cube = createCubeMap(size, mips, GL_RGBA16F);
    glBindFramebuffer(GL_FRAMEBUFFER, m_fbo);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    m_equirect.use();
    m_equirect.set("uYaw", glm::vec2(std::cos(yaw), std::sin(yaw)));
    m_equirect.set("uClampLuminance", clampLuminance);
    glBindTextureUnit(0, equirect);
    renderCube(m_equirect, cube, size, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glGenerateTextureMipmap(cube);
    return cube;
}

void IBL::convolve(GLuint sourceCube, int sourceSize, EnvMaps& out, int irradianceSize, int prefilterSize, int mips) {
    if (!out.irradiance) {
        out.irradiance = createCubeMap(irradianceSize, 1, GL_RGBA16F);
        out.irradianceSize = irradianceSize;
        out.prefiltered = createCubeMap(prefilterSize, mips, GL_RGBA16F);
        out.prefilterSize = prefilterSize;
        out.prefilterMips = mips;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, m_fbo);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glBindTextureUnit(0, sourceCube);

    m_irradiance.use();
    m_irradiance.set("uSourceSize", static_cast<float>(sourceSize));
    renderCube(m_irradiance, out.irradiance, out.irradianceSize, 0);

    m_prefilter.use();
    m_prefilter.set("uSourceSize", static_cast<float>(sourceSize));
    for (int mip = 0; mip < out.prefilterMips; ++mip) {
        int s = std::max(1, out.prefilterSize >> mip);
        m_prefilter.set("uRoughness", static_cast<float>(mip) / static_cast<float>(out.prefilterMips - 1));
        renderCube(m_prefilter, out.prefiltered, s, mip);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

GLuint createCubeMapArray(int size, int mips, int cubes, GLenum internalFormat) {
    GLuint tex;
    glCreateTextures(GL_TEXTURE_CUBE_MAP_ARRAY, 1, &tex);
    glTextureStorage3D(tex, mips, internalFormat, size, size, cubes * 6);
    glTextureParameteri(tex, GL_TEXTURE_MIN_FILTER, mips > 1 ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
    glTextureParameteri(tex, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTextureParameteri(tex, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTextureParameteri(tex, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTextureParameteri(tex, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
    return tex;
}

// Probe update: convolve a freshly captured cube into one layer of the probe arrays.
// blend < 1 mixes the new result with the previous one (hardware blending with a
// constant alpha), so lighting changes (time of day, lamps switched) fade smoothly
// over a few updates instead of popping, and repeated updates converge to the
// multi-bounce solution (each capture sees the previous bounce in the probes).
void IBL::convolveIntoArray(GLuint sourceCube, int sourceSize, GLuint irrArray, int irrSize, GLuint preArray,
                            int preSize, int preMips, int probe, float blend) {
    glBindFramebuffer(GL_FRAMEBUFFER, m_fbo);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    if (blend < 0.999f) {
        glEnable(GL_BLEND);
        glBlendColor(0.0f, 0.0f, 0.0f, blend);
        glBlendFunc(GL_CONSTANT_ALPHA, GL_ONE_MINUS_CONSTANT_ALPHA);
    } else {
        glDisable(GL_BLEND);
    }
    glBindTextureUnit(0, sourceCube);
    m_irradiance.use();
    m_irradiance.set("uSourceSize", static_cast<float>(sourceSize));
    renderCube(m_irradiance, irrArray, irrSize, 0, probe * 6);
    m_prefilter.use();
    m_prefilter.set("uSourceSize", static_cast<float>(sourceSize));
    for (int mip = 0; mip < preMips; ++mip) {
        int sz = std::max(1, preSize >> mip);
        m_prefilter.set("uRoughness", static_cast<float>(mip) / static_cast<float>(preMips - 1));
        renderCube(m_prefilter, preArray, sz, mip, probe * 6);
    }
    glDisable(GL_BLEND);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

} // namespace sv
