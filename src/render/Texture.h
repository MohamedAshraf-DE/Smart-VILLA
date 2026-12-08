#pragma once
// Texture loading, GPU block compression and caching.
//
// Colour handling: albedo / emissive images are stored in sRGB (gamma-encoded) and
// uploaded with an sRGB internal format so the GPU converts them to LINEAR values
// when sampled. Data maps (normal, roughness, metallic, AO) are already linear and
// must NOT be gamma-decoded. All lighting is computed in linear space; the final
// image is encoded back to sRGB once, in the tone-mapping shader.
//
// Memory: every texture is block-compressed (BCn / S3TC / RGTC) - 4 to 8x smaller
// than RGBA8 and faster to sample:
//     Color   -> BC1 (sRGB) or BC3 (sRGB + alpha, for cut-out leaves)
//     Normal  -> BC5 (two channels X,Y; Z is rebuilt in the shader)
//     Linear  -> BC1 (packed AO / roughness / metallic)
//     Single  -> BC4 (one channel)
// Mip maps are generated on the CPU (sRGB-correct averaging; alpha mips keep the same
// alpha-test coverage so trees do not go bald in the distance), compressed with
// stb_dxt on all cores and written to assets/cache/textures. Later starts read the
// cached blocks directly (no JPEG decode, no compression).
//
// Loading is two-phase: request() returns a handle immediately, flush() processes
// everything pending in parallel, then uploads on the main (GL) thread.
#include "render/GL.h"

#include <glm/glm.hpp>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace sv {

enum class TexUsage {
    Color,      // sRGB colour (+alpha)
    Normal,     // tangent-space normal, XY only
    Linear,     // generic linear RGB data (packed AO/rough/metal)
    Single      // one linear channel (roughness, AO, mask)
};

struct Texture {
    GLuint id = 0;
    int width = 0, height = 0;
    std::string path;
    size_t gpuBytes = 0;
    bool hasAlpha = false;
    ~Texture() { if (id) glDeleteTextures(1, &id); }
};
using TexturePtr = std::shared_ptr<Texture>;

class TextureCache {
public:
    TexturePtr request(const std::string& path, TexUsage usage);
    // Encoded image that lives in memory (embedded GLB textures). Identical images
    // embedded in different files are detected by content hash and shared.
    TexturePtr requestFromMemory(const std::string& key, const unsigned char* data, size_t size, TexUsage usage);
    void flush();                                 // decode/compress pending (parallel) + upload

    TexturePtr solid(const glm::vec4& linearRGBA);   // 1x1 texture
    TexturePtr white();
    TexturePtr flatNormal();

    size_t totalGpuBytes() const;
    size_t count() const { return m_cache.size(); }
    double lastFlushSeconds() const { return m_lastFlush; }
    void   clear();

    int maxSize = 2048;          // larger images drop their top mip levels
    std::string cacheDir;        // set by the application (assets/cache/textures/)

    struct Stats { int cachedHits = 0, compressed = 0, failed = 0; size_t uncompressedBytes = 0; };
    const Stats& stats() const { return m_stats; }

private:
    struct Level { int w, h; std::vector<unsigned char> data; };
    struct Pending {
        TexturePtr tex;
        TexUsage usage;
        std::vector<unsigned char> encoded;   // used when loading from memory
        unsigned long long sourceStamp = 0;   // size/mtime or content hash -> cache key
        std::string cacheFile;
        GLenum format = 0;
        std::vector<Level> levels;
        bool hasAlpha = false;
        bool ok = false;
        bool fromCache = false;
        std::string error;
    };
    void process(Pending& p) const;   // runs on worker threads

    std::unordered_map<std::string, TexturePtr> m_cache;
    std::vector<Pending> m_pending;
    TexturePtr m_white, m_flat;
    double m_lastFlush = 0.0;
    Stats m_stats;
};

void setAnisotropy(GLuint tex);   // max supported anisotropic filtering for a mip-mapped 2D texture
unsigned long long hashBytes(const void* data, size_t size, unsigned long long seed = 1469598103934665603ull);

} // namespace sv
