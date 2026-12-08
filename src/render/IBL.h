#pragma once
// Image-based lighting pre-computation (all on the GPU):
//   environment cube map  -> diffuse irradiance cube map (cosine convolution)
//                         -> specular pre-filtered cube map (GGX, one roughness per mip)
//   + the 2D BRDF integration LUT (computed once)
// Used both for the sky HDRI and for the interior light probes that the renderer
// captures from inside the room.
#include "render/Mesh.h"
#include "render/Shader.h"

#include <glm/glm.hpp>
#include <memory>

namespace sv {

struct EnvMaps {
    GLuint irradiance = 0;   int irradianceSize = 0;
    GLuint prefiltered = 0;  int prefilterSize = 0;  int prefilterMips = 0;
    void destroy();
};

class IBL {
public:
    ~IBL();
    bool init();

    // Equirect HDRI -> cube map (mip-mapped RGBA16F), rotated by yaw, sun clamped.
    GLuint equirectToCube(GLuint equirect, int size, float yawRadians, float clampLuminance);
    // Convolve a mip-mapped cube map into irradiance + prefiltered maps (allocated on first use).
    void   convolve(GLuint sourceCube, int sourceSize, EnvMaps& out, int irradianceSize, int prefilterSize, int mips);
    // Convolve into layer 'probe' of cube-map arrays, blended with the previous content.
    void   convolveIntoArray(GLuint sourceCube, int sourceSize, GLuint irrArray, int irrSize, GLuint preArray,
                             int preSize, int preMips, int probe, float blend);

    GLuint brdfLUT() const { return m_brdfLUT; }
    GLuint captureFBO() const { return m_fbo; }

    // View matrices of the 6 cube faces in OpenGL face order (+X -X +Y -Y +Z -Z).
    static glm::mat4 faceView(int face, const glm::vec3& eye);
    static glm::mat4 faceProjection(float nearZ, float farZ);

    bool reloadShaders();

    // Validation: reads a texture level back and counts NaN/Inf texels (an invalid value in
    // an IBL map would spread through lighting, auto exposure and bloom to the whole frame).
    static size_t countNonFinite(GLuint texture, int level);

private:
    void renderCube(Shader& s, GLuint targetCube, int size, int mip, int layerBase = 0);

    Shader m_equirect, m_irradiance, m_prefilter, m_brdf;
    std::shared_ptr<Mesh> m_cube;
    GLuint m_fbo = 0, m_brdfLUT = 0, m_emptyVAO = 0;
};

GLuint createCubeMap(int size, int mips, GLenum internalFormat);
GLuint createCubeMapArray(int size, int mips, int cubes, GLenum internalFormat);

} // namespace sv
