#pragma once
// Texture loading and caching.
//
// Colour handling: albedo / emissive images are stored in sRGB (gamma-encoded) and
// uploaded with an SRGB8 internal format so the GPU converts them to LINEAR values
// when sampled. Data maps (normal, roughness, metallic, AO) are already linear and
// must NOT be gamma-decoded. All lighting is computed in linear space; the final
// image is encoded back to sRGB once, in the tone-mapping shader.
//
// Loading is two-phase so ~40 JPEGs decode in parallel on all CPU cores:
//   request() returns a handle immediately, flush() decodes everything pending in
//   parallel and then uploads to the GPU on the main (GL) thread.
#include "render/GL.h"

#include <glm/glm.hpp>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace sv {

enum class TexUsage {
    Color,      // sRGB colour (+alpha)          -> GL_SRGB8_ALPHA8
    Normal,     // tangent-space normal, XY only -> GL_RG8 (Z rebuilt in the shader)
    Linear,     // generic linear RGB data (packed AO/rough/metal) -> GL_RGB8
    Single      // one linear channel (roughness) -> GL_R8
};

struct Texture {
    GLuint id = 0;
    int width = 0, height = 0;
    std::string path;
    size_t gpuBytes = 0;
    ~Texture() { if (id) glDeleteTextures(1, &id); }
};
using TexturePtr = std::shared_ptr<Texture>;

class TextureCache {
public:
    TexturePtr request(const std::string& path, TexUsage usage);
    // Encoded image that lives in memory (embedded GLB textures).
    TexturePtr requestFromMemory(const std::string& key, const unsigned char* data, size_t size, TexUsage usage);
    void flush();                                 // decode pending (parallel) + upload

    TexturePtr solid(const glm::vec4& linearRGBA);   // 1x1 texture
    TexturePtr white();
    TexturePtr flatNormal();

    size_t totalGpuBytes() const;
    size_t count() const { return m_cache.size(); }
    double lastFlushSeconds() const { return m_lastFlush; }
    void   clear();

private:
    struct Pending {
        TexturePtr tex;
        TexUsage usage;
        std::vector<unsigned char> encoded;   // used when loading from memory
        unsigned char* pixels = nullptr;
        int w = 0, h = 0, channels = 0;
    };
    std::unordered_map<std::string, TexturePtr> m_cache;
    std::vector<Pending> m_pending;
    TexturePtr m_white, m_flat;
    double m_lastFlush = 0.0;
};

void setAnisotropy(GLuint tex);   // max supported anisotropic filtering for a mip-mapped 2D texture

} // namespace sv
