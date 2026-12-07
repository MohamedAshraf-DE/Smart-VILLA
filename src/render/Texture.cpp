#include "render/Texture.h"

#include "core/Log.h"
#include "core/Timer.h"

#include <algorithm>
#include <execution>
#include <stb_image.h>

namespace sv {

static std::string cacheKey(const std::string& path, TexUsage usage) {
    return path + "#" + std::to_string(static_cast<int>(usage));
}

TexturePtr TextureCache::request(const std::string& path, TexUsage usage) {
    std::string key = cacheKey(path, usage);
    auto it = m_cache.find(key);
    if (it != m_cache.end()) return it->second;
    auto tex = std::make_shared<Texture>();
    tex->path = path;
    m_cache[key] = tex;
    m_pending.push_back({tex, usage, {}, nullptr, 0, 0, 0});
    return tex;
}

TexturePtr TextureCache::requestFromMemory(const std::string& key, const unsigned char* data, size_t size, TexUsage usage) {
    std::string k = cacheKey(key, usage);
    auto it = m_cache.find(k);
    if (it != m_cache.end()) return it->second;
    auto tex = std::make_shared<Texture>();
    tex->path = key;
    m_cache[k] = tex;
    Pending p{tex, usage, std::vector<unsigned char>(data, data + size), nullptr, 0, 0, 0};
    m_pending.push_back(std::move(p));
    return tex;
}

void setAnisotropy(GLuint tex) {
    static float maxAniso = -1.0f;
    if (maxAniso < 0.0f) glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &maxAniso);
    glTextureParameterf(tex, GL_TEXTURE_MAX_ANISOTROPY_EXT, std::min(16.0f, maxAniso));
}

void TextureCache::flush() {
    if (m_pending.empty()) return;
    Timer t;
    // OpenGL's texture origin is the bottom-left corner, images are stored top row first.
    // Flipping on load keeps "image up" == "+v", which is what OpenGL-convention (nor_gl)
    // normal maps and Assimp's UVs (already converted to bottom-left origin) expect.
    stbi_set_flip_vertically_on_load(1);

    std::for_each(std::execution::par, m_pending.begin(), m_pending.end(), [](Pending& p) {
        int desired = p.usage == TexUsage::Color ? 4 : p.usage == TexUsage::Single ? 1 :
                      p.usage == TexUsage::Normal ? 3 : 3;
        if (p.encoded.empty())
            p.pixels = stbi_load(p.tex->path.c_str(), &p.w, &p.h, &p.channels, desired);
        else
            p.pixels = stbi_load_from_memory(p.encoded.data(), static_cast<int>(p.encoded.size()),
                                             &p.w, &p.h, &p.channels, desired);
    });

    for (Pending& p : m_pending) {
        if (!p.pixels) {
            LOG_ERROR("texture load failed: %s (%s)", p.tex->path.c_str(), stbi_failure_reason());
            // magenta 1x1 so the problem is visible instead of crashing
            unsigned char mag[4] = {255, 0, 255, 255};
            glCreateTextures(GL_TEXTURE_2D, 1, &p.tex->id);
            glTextureStorage2D(p.tex->id, 1, GL_RGBA8, 1, 1);
            glTextureSubImage2D(p.tex->id, 0, 0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, mag);
            continue;
        }
        GLenum internal = GL_RGB8, format = GL_RGB;
        std::vector<unsigned char> rg;
        const unsigned char* src = p.pixels;
        switch (p.usage) {
            case TexUsage::Color:  internal = GL_SRGB8_ALPHA8; format = GL_RGBA; break;
            case TexUsage::Single: internal = GL_R8; format = GL_RED; break;
            case TexUsage::Linear: internal = GL_RGB8; format = GL_RGB; break;
            case TexUsage::Normal: {
                // keep X,Y only; Z = sqrt(1 - x^2 - y^2) is reconstructed in the shader
                internal = GL_RG8; format = GL_RG;
                rg.resize(static_cast<size_t>(p.w) * p.h * 2);
                for (size_t i = 0, n = static_cast<size_t>(p.w) * p.h; i < n; ++i) {
                    rg[2 * i] = p.pixels[3 * i];
                    rg[2 * i + 1] = p.pixels[3 * i + 1];
                }
                src = rg.data();
                break;
            }
        }
        int levels = 1 + static_cast<int>(std::floor(std::log2(std::max(p.w, p.h))));
        GLuint id;
        glCreateTextures(GL_TEXTURE_2D, 1, &id);
        glTextureStorage2D(id, levels, internal, p.w, p.h);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTextureSubImage2D(id, 0, 0, 0, p.w, p.h, format, GL_UNSIGNED_BYTE, src);
        glGenerateTextureMipmap(id);
        glTextureParameteri(id, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTextureParameteri(id, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTextureParameteri(id, GL_TEXTURE_WRAP_S, GL_REPEAT);
        glTextureParameteri(id, GL_TEXTURE_WRAP_T, GL_REPEAT);
        setAnisotropy(id);
        p.tex->id = id;
        p.tex->width = p.w;
        p.tex->height = p.h;
        int bpp = internal == GL_SRGB8_ALPHA8 ? 4 : internal == GL_RG8 ? 2 : internal == GL_R8 ? 1 : 4; // RGB8 is padded
        p.tex->gpuBytes = static_cast<size_t>(p.w) * p.h * bpp * 4 / 3;
        stbi_image_free(p.pixels);
    }
    m_lastFlush = t.elapsed();
    LOG_INFO("textures: decoded + uploaded %zu images in %.2f s", m_pending.size(), m_lastFlush);
    m_pending.clear();
}

TexturePtr TextureCache::solid(const glm::vec4& c) {
    auto tex = std::make_shared<Texture>();
    unsigned char px[4];
    for (int i = 0; i < 4; ++i) px[i] = static_cast<unsigned char>(std::clamp(c[i], 0.0f, 1.0f) * 255.0f + 0.5f);
    glCreateTextures(GL_TEXTURE_2D, 1, &tex->id);
    glTextureStorage2D(tex->id, 1, GL_RGBA8, 1, 1);
    glTextureSubImage2D(tex->id, 0, 0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
    glTextureParameteri(tex->id, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTextureParameteri(tex->id, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    tex->width = tex->height = 1;
    tex->path = "<solid>";
    return tex;
}

TexturePtr TextureCache::white() {
    if (!m_white) m_white = solid(glm::vec4(1.0f));
    return m_white;
}

TexturePtr TextureCache::flatNormal() {
    if (!m_flat) m_flat = solid(glm::vec4(0.5f, 0.5f, 1.0f, 1.0f));
    return m_flat;
}

size_t TextureCache::totalGpuBytes() const {
    size_t s = 0;
    for (auto& kv : m_cache) s += kv.second->gpuBytes;
    return s;
}

void TextureCache::clear() {
    m_cache.clear();
    m_pending.clear();
    m_white.reset();
    m_flat.reset();
}

} // namespace sv
