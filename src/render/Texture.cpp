#include "render/Texture.h"

#include "core/Log.h"
#include "core/Timer.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <execution>
#include <filesystem>
#include <fstream>
#include <stb_dxt.h>
#include <stb_image.h>

namespace sv {

namespace {

constexpr char kMagic[4] = {'S', 'V', 'T', '3'};   // bump when the processing changes

std::string usageKey(const std::string& path, TexUsage usage) {
    return path + "#" + std::to_string(static_cast<int>(usage));
}

// ---- sRGB <-> linear (exact transfer function, LUT for decoding) -------------------
const std::array<float, 256>& srgbToLinearLUT() {
    static const std::array<float, 256> lut = [] {
        std::array<float, 256> t{};
        for (int i = 0; i < 256; ++i) {
            float c = i / 255.0f;
            t[i] = c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
        }
        return t;
    }();
    return lut;
}
unsigned char linearToSrgb8(float v) {
    v = std::clamp(v, 0.0f, 1.0f);
    float s = v <= 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f;
    return static_cast<unsigned char>(s * 255.0f + 0.5f);
}
unsigned char toByte(float v) { return static_cast<unsigned char>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); }

// 2x2 box filter of a float image with c channels (odd sizes clamp at the border)
std::vector<float> downsample(const std::vector<float>& src, int w, int h, int c, int& ow, int& oh) {
    ow = std::max(1, w / 2);
    oh = std::max(1, h / 2);
    std::vector<float> dst(static_cast<size_t>(ow) * oh * c);
    for (int y = 0; y < oh; ++y)
        for (int x = 0; x < ow; ++x) {
            int x0 = std::min(2 * x, w - 1), x1 = std::min(2 * x + 1, w - 1);
            int y0 = std::min(2 * y, h - 1), y1 = std::min(2 * y + 1, h - 1);
            for (int k = 0; k < c; ++k) {
                float s = src[(static_cast<size_t>(y0) * w + x0) * c + k] + src[(static_cast<size_t>(y0) * w + x1) * c + k] +
                          src[(static_cast<size_t>(y1) * w + x0) * c + k] + src[(static_cast<size_t>(y1) * w + x1) * c + k];
                dst[(static_cast<size_t>(y) * ow + x) * c + k] = 0.25f * s;
            }
        }
    return dst;
}

// Alpha-test coverage preservation (Castano 2010): scale the alpha of a mip so the
// fraction of texels passing the 0.5 cut-off matches the full-resolution image.
float coverage(const std::vector<float>& img, float scale) {
    size_t n = img.size() / 4, pass = 0;
    for (size_t i = 0; i < n; ++i) pass += img[i * 4 + 3] * scale > 0.5f ? 1 : 0;
    return static_cast<float>(pass) / static_cast<float>(std::max<size_t>(1, n));
}
void preserveCoverage(std::vector<float>& img, float target) {
    float lo = 0.0f, hi = 4.0f;
    for (int i = 0; i < 12; ++i) {
        float mid = 0.5f * (lo + hi);
        if (coverage(img, mid) < target) lo = mid; else hi = mid;
    }
    float s = 0.5f * (lo + hi);
    for (size_t i = 3; i < img.size(); i += 4) img[i] = std::min(1.0f, img[i] * s);
}

// Block-compress one level. bytesPerBlock 8 (BC1/BC4) or 16 (BC3/BC5).
std::vector<unsigned char> compressLevel(const std::vector<unsigned char>& px, int w, int h, int channels, GLenum fmt) {
    const int bw = (w + 3) / 4, bh = (h + 3) / 4;
    const bool bc3 = fmt == GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT5_EXT;
    const bool bc4 = fmt == GL_COMPRESSED_RED_RGTC1, bc5 = fmt == GL_COMPRESSED_RG_RGTC2;
    const int blockBytes = (bc3 || bc5) ? 16 : 8;
    std::vector<unsigned char> out(static_cast<size_t>(bw) * bh * blockBytes);
    unsigned char block[64];
    for (int by = 0; by < bh; ++by)
        for (int bx = 0; bx < bw; ++bx) {
            for (int j = 0; j < 4; ++j)
                for (int i = 0; i < 4; ++i) {
                    int x = std::min(bx * 4 + i, w - 1), y = std::min(by * 4 + j, h - 1);
                    const unsigned char* s = &px[(static_cast<size_t>(y) * w + x) * channels];
                    int o = j * 4 + i;
                    if (bc4) block[o] = s[0];
                    else if (bc5) { block[o * 2] = s[0]; block[o * 2 + 1] = s[1]; }
                    else {
                        block[o * 4 + 0] = s[0];
                        block[o * 4 + 1] = channels > 1 ? s[1] : s[0];
                        block[o * 4 + 2] = channels > 2 ? s[2] : s[0];
                        block[o * 4 + 3] = channels > 3 ? s[3] : 255;
                    }
                }
            unsigned char* dst = &out[(static_cast<size_t>(by) * bw + bx) * blockBytes];
            if (bc4) stb_compress_bc4_block(dst, block);
            else if (bc5) stb_compress_bc5_block(dst, block);
            else stb_compress_dxt_block(dst, block, bc3 ? 1 : 0, STB_DXT_HIGHQUAL);
        }
    return out;
}

bool readCache(const std::string& file, GLenum& fmt, bool& alpha, std::vector<std::pair<std::array<int, 2>, std::vector<unsigned char>>>& levels) {
    std::ifstream f(file, std::ios::binary);
    if (!f) return false;
    char magic[4];
    uint32_t hdr[5];
    f.read(magic, 4);
    f.read(reinterpret_cast<char*>(hdr), sizeof(hdr));
    if (!f || std::memcmp(magic, kMagic, 4) != 0) return false;
    fmt = hdr[0];
    alpha = hdr[4] != 0;
    int w = static_cast<int>(hdr[1]), h = static_cast<int>(hdr[2]), n = static_cast<int>(hdr[3]);
    if (n <= 0 || n > 16) return false;
    for (int i = 0; i < n; ++i) {
        uint32_t size = 0;
        f.read(reinterpret_cast<char*>(&size), 4);
        std::vector<unsigned char> d(size);
        f.read(reinterpret_cast<char*>(d.data()), size);
        if (!f) return false;
        levels.push_back({{w, h}, std::move(d)});
        w = std::max(1, w / 2);
        h = std::max(1, h / 2);
    }
    return true;
}

} // namespace

unsigned long long hashBytes(const void* data, size_t size, unsigned long long seed) {
    const unsigned char* p = static_cast<const unsigned char*>(data);
    unsigned long long h = seed;
    for (size_t i = 0; i < size; ++i) { h ^= p[i]; h *= 1099511628211ull; }
    return h;
}

// ------------------------------------------------------------------------------------
TexturePtr TextureCache::request(const std::string& path, TexUsage usage) {
    std::string key = usageKey(path, usage);
    auto it = m_cache.find(key);
    if (it != m_cache.end()) return it->second;
    auto tex = std::make_shared<Texture>();
    tex->path = path;
    m_cache[key] = tex;
    Pending p;
    p.tex = tex;
    p.usage = usage;
    std::error_code ec;
    auto size = std::filesystem::file_size(path, ec);
    auto time = std::filesystem::last_write_time(path, ec);
    unsigned long long stamp = static_cast<unsigned long long>(size) * 31ull + static_cast<unsigned long long>(time.time_since_epoch().count());
    p.sourceStamp = hashBytes(path.data(), path.size(), stamp);
    m_pending.push_back(std::move(p));
    return tex;
}

TexturePtr TextureCache::requestFromMemory(const std::string& key, const unsigned char* data, size_t size, TexUsage usage) {
    unsigned long long h = hashBytes(data, size);
    std::string k = usageKey("mem:" + std::to_string(h), usage);   // content hash -> duplicates are shared
    auto it = m_cache.find(k);
    if (it != m_cache.end()) return it->second;
    auto tex = std::make_shared<Texture>();
    tex->path = key;
    m_cache[k] = tex;
    Pending p;
    p.tex = tex;
    p.usage = usage;
    p.encoded.assign(data, data + size);
    p.sourceStamp = h;
    m_pending.push_back(std::move(p));
    return tex;
}

void setAnisotropy(GLuint tex) {
    static float maxAniso = -1.0f;
    if (maxAniso < 0.0f) glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &maxAniso);
    glTextureParameterf(tex, GL_TEXTURE_MAX_ANISOTROPY_EXT, std::min(16.0f, maxAniso));
}

// Runs on a worker thread: cache lookup, or decode -> mips -> block compression -> cache write.
void TextureCache::process(Pending& p) const {
    char name[64];
    unsigned long long key = p.sourceStamp ^ (static_cast<unsigned long long>(p.usage) * 0x9E3779B97F4A7C15ull) ^
                             (static_cast<unsigned long long>(maxSize) << 40);
    std::snprintf(name, sizeof(name), "%016llx.svt", key);
    p.cacheFile = cacheDir.empty() ? std::string() : cacheDir + name;

    std::vector<std::pair<std::array<int, 2>, std::vector<unsigned char>>> cached;
    if (!p.cacheFile.empty() && readCache(p.cacheFile, p.format, p.hasAlpha, cached)) {
        for (auto& c : cached) p.levels.push_back({c.first[0], c.first[1], std::move(c.second)});
        p.ok = p.fromCache = true;
        return;
    }

    const int desired = p.usage == TexUsage::Color ? 4 : p.usage == TexUsage::Single ? 1 : 3;
    int w = 0, h = 0, n = 0;
    unsigned char* pixels = p.encoded.empty()
        ? stbi_load(p.tex->path.c_str(), &w, &h, &n, desired)
        : stbi_load_from_memory(p.encoded.data(), static_cast<int>(p.encoded.size()), &w, &h, &n, desired);
    if (!pixels) { p.error = stbi_failure_reason() ? stbi_failure_reason() : "decode failed"; return; }

    // ---- float working copy in the space where averaging is correct ------------------
    int c = p.usage == TexUsage::Color ? 4 : p.usage == TexUsage::Normal ? 3 : p.usage == TexUsage::Single ? 1 : 3;
    std::vector<float> img(static_cast<size_t>(w) * h * c);
    const auto& lut = srgbToLinearLUT();
    size_t count = static_cast<size_t>(w) * h;
    p.hasAlpha = false;
    for (size_t i = 0; i < count; ++i)
        for (int k = 0; k < c; ++k) {
            unsigned char b = pixels[i * desired + k];
            if (p.usage == TexUsage::Color) {
                img[i * c + k] = k < 3 ? lut[b] : b / 255.0f;
                if (k == 3 && b < 250) p.hasAlpha = true;
            } else if (p.usage == TexUsage::Normal) img[i * c + k] = b / 255.0f * 2.0f - 1.0f;
            else img[i * c + k] = b / 255.0f;
        }
    stbi_image_free(pixels);
    p.encoded.clear();
    p.encoded.shrink_to_fit();

    switch (p.usage) {
        case TexUsage::Color: p.format = p.hasAlpha ? GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT5_EXT : GL_COMPRESSED_SRGB_S3TC_DXT1_EXT; break;
        case TexUsage::Normal: p.format = GL_COMPRESSED_RG_RGTC2; break;
        case TexUsage::Linear: p.format = GL_COMPRESSED_RGB_S3TC_DXT1_EXT; break;
        case TexUsage::Single: p.format = GL_COMPRESSED_RED_RGTC1; break;
    }
    const float targetCoverage = p.hasAlpha ? coverage(img, 1.0f) : 0.0f;

    // ---- mip chain: level 0 .. 1x1, dropping levels above maxSize --------------------
    int lw = w, lh = h;
    std::vector<float> level = std::move(img);
    while (true) {
        if (std::max(lw, lh) <= maxSize) {
            std::vector<unsigned char> bytes;
            int outC = p.usage == TexUsage::Normal ? 2 : c;
            bytes.resize(static_cast<size_t>(lw) * lh * outC);
            for (size_t i = 0, m = static_cast<size_t>(lw) * lh; i < m; ++i) {
                if (p.usage == TexUsage::Color) {
                    for (int k = 0; k < 3; ++k) bytes[i * 4 + k] = linearToSrgb8(level[i * 4 + k]);
                    bytes[i * 4 + 3] = toByte(level[i * 4 + 3]);
                } else if (p.usage == TexUsage::Normal) {
                    glm::vec3 nv(level[i * 3], level[i * 3 + 1], level[i * 3 + 2]);
                    float len = glm::length(nv);
                    nv = len > 1e-6f ? nv / len : glm::vec3(0, 0, 1);
                    bytes[i * 2] = toByte(nv.x * 0.5f + 0.5f);
                    bytes[i * 2 + 1] = toByte(nv.y * 0.5f + 0.5f);
                } else {
                    for (int k = 0; k < c; ++k) bytes[i * c + k] = toByte(level[i * c + k]);
                }
            }
            p.levels.push_back({lw, lh, compressLevel(bytes, lw, lh, outC, p.format)});
        }
        if (lw == 1 && lh == 1) break;
        int nw, nh;
        level = downsample(level, lw, lh, c, nw, nh);
        if (p.hasAlpha) preserveCoverage(level, targetCoverage);
        lw = nw;
        lh = nh;
    }

    if (!p.cacheFile.empty()) {
        std::ofstream f(p.cacheFile, std::ios::binary);
        uint32_t hdr[5] = {p.format, static_cast<uint32_t>(p.levels[0].w), static_cast<uint32_t>(p.levels[0].h),
                           static_cast<uint32_t>(p.levels.size()), p.hasAlpha ? 1u : 0u};
        f.write(kMagic, 4);
        f.write(reinterpret_cast<const char*>(hdr), sizeof(hdr));
        for (auto& l : p.levels) {
            uint32_t size = static_cast<uint32_t>(l.data.size());
            f.write(reinterpret_cast<const char*>(&size), 4);
            f.write(reinterpret_cast<const char*>(l.data.data()), size);
        }
    }
    p.ok = true;
}

void TextureCache::flush() {
    if (m_pending.empty()) return;
    Timer t;
    // OpenGL's texture origin is the bottom-left corner, images are stored top row first.
    // Flipping on load keeps "image up" == "+v", which is what OpenGL-convention (nor_gl)
    // normal maps and Assimp's UVs (already converted to bottom-left origin) expect.
    stbi_set_flip_vertically_on_load(1);
    if (!cacheDir.empty()) std::filesystem::create_directories(cacheDir);

    std::for_each(std::execution::par, m_pending.begin(), m_pending.end(), [this](Pending& p) { process(p); });

    int hits = 0;
    for (Pending& p : m_pending) {
        if (!p.ok) {
            LOG_ERROR("texture load failed: %s (%s)", p.tex->path.c_str(), p.error.c_str());
            m_stats.failed++;
            unsigned char mag[4] = {255, 0, 255, 255};   // magenta: visible instead of a crash
            glCreateTextures(GL_TEXTURE_2D, 1, &p.tex->id);
            glTextureStorage2D(p.tex->id, 1, GL_RGBA8, 1, 1);
            glTextureSubImage2D(p.tex->id, 0, 0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, mag);
            continue;
        }
        GLuint id;
        glCreateTextures(GL_TEXTURE_2D, 1, &id);
        glTextureStorage2D(id, static_cast<GLsizei>(p.levels.size()), p.format, p.levels[0].w, p.levels[0].h);
        size_t bytes = 0;
        for (size_t l = 0; l < p.levels.size(); ++l) {
            const Level& L = p.levels[l];
            glCompressedTextureSubImage2D(id, static_cast<GLint>(l), 0, 0, L.w, L.h, p.format, static_cast<GLsizei>(L.data.size()), L.data.data());
            bytes += L.data.size();
        }
        glTextureParameteri(id, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTextureParameteri(id, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTextureParameteri(id, GL_TEXTURE_WRAP_S, GL_REPEAT);
        glTextureParameteri(id, GL_TEXTURE_WRAP_T, GL_REPEAT);
        setAnisotropy(id);
        p.tex->id = id;
        p.tex->width = p.levels[0].w;
        p.tex->height = p.levels[0].h;
        p.tex->gpuBytes = bytes;
        p.tex->hasAlpha = p.hasAlpha;
        int ch = p.usage == TexUsage::Color ? 4 : p.usage == TexUsage::Normal ? 2 : p.usage == TexUsage::Single ? 1 : 4;
        m_stats.uncompressedBytes += static_cast<size_t>(p.levels[0].w) * p.levels[0].h * ch * 4 / 3;
        if (p.fromCache) { ++hits; m_stats.cachedHits++; } else m_stats.compressed++;
    }
    m_lastFlush = t.elapsed();
    LOG_INFO("textures: %zu images ready in %.2f s (%d from the compressed cache, %zu newly compressed)", m_pending.size(),
             m_lastFlush, hits, m_pending.size() - hits);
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
