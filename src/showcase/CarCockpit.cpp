#include "showcase/CarCockpit.h"

#include "assets/ModelLoader.h"
#include "render/Texture.h"

#include "core/Log.h"
#include "core/Paths.h"
#include "render/Primitives.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_inverse.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <stb_truetype.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <string>

namespace sv {

namespace {

// =====================================================================================
// Geometry
// =====================================================================================

// Indexed triangles with explicit (smooth or split) normals. Triangles are wound so that
// their face normal agrees with the vertex normals, so builders need not care about order.
struct Geo {
    std::vector<Vertex> v;
    std::vector<uint32_t> i;

    uint32_t vert(const glm::vec3& p, const glm::vec3& n, const glm::vec2& uv) {
        glm::vec3 t = std::abs(n.y) < 0.95f ? glm::normalize(glm::cross(glm::vec3(0, 1, 0), n)) : glm::vec3(1, 0, 0);
        v.push_back({p, n, uv, glm::vec4(t, 1.0f)});
        return static_cast<uint32_t>(v.size() - 1);
    }
    void tri(uint32_t a, uint32_t b, uint32_t c) {
        glm::vec3 fn = glm::cross(v[b].position - v[a].position, v[c].position - v[a].position);
        if (glm::dot(fn, v[a].normal + v[b].normal + v[c].normal) < 0.0f) std::swap(b, c);
        i.insert(i.end(), {a, b, c});
    }
    void quad(uint32_t a, uint32_t b, uint32_t c, uint32_t d) { tri(a, b, c); tri(a, c, d); }
    // appends another geometry (or a MeshBuilder's) transformed by xf
    void append(const std::vector<Vertex>& sv, const std::vector<uint32_t>& si, const glm::mat4& xf) {
        const uint32_t base = static_cast<uint32_t>(v.size());
        const glm::mat3 nm = glm::inverseTranspose(glm::mat3(xf));
        for (Vertex x : sv) {
            x.position = glm::vec3(xf * glm::vec4(x.position, 1.0f));
            x.normal = glm::normalize(nm * x.normal);
            x.tangent = glm::vec4(glm::normalize(glm::mat3(xf) * glm::vec3(x.tangent)), x.tangent.w);
            v.push_back(x);
        }
        for (uint32_t k : si) i.push_back(base + k);
    }
    void append(const Geo& g, const glm::mat4& xf = glm::mat4(1.0f)) { append(g.v, g.i, xf); }
    void append(const MeshBuilder& b, const glm::mat4& xf = glm::mat4(1.0f)) { append(b.vertices(), b.indices(), xf); }
    void box(const glm::vec3& mn, const glm::vec3& mx, const glm::mat4& xf = glm::mat4(1.0f)) {
        MeshBuilder b;
        b.addBox(mn, mx);
        append(b, xf);
    }
    std::shared_ptr<Mesh> mesh() const {
        auto m = std::make_shared<Mesh>();
        m->upload(v, i);
        return m;
    }
};

float cross2(const glm::vec2& a, const glm::vec2& b, const glm::vec2& c) { return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x); }
float signedArea(const std::vector<glm::vec2>& p) {
    float a = 0.0f;
    for (size_t k = 0; k < p.size(); ++k) {
        const glm::vec2 &u = p[k], &w = p[(k + 1) % p.size()];
        a += u.x * w.y - w.x * u.y;
    }
    return 0.5f * a;
}

// Ear clipping of a simple polygon (either winding): triangle index triples.
std::vector<int> triangulate(const std::vector<glm::vec2>& p) {
    std::vector<int> idx(p.size()), out;
    for (size_t k = 0; k < p.size(); ++k) idx[k] = static_cast<int>(k);
    const float s = signedArea(p) >= 0.0f ? 1.0f : -1.0f;
    while (idx.size() > 3) {
        bool clipped = false;
        const size_t n = idx.size();
        for (size_t k = 0; k < n && !clipped; ++k) {
            int a = idx[(k + n - 1) % n], b = idx[k], c = idx[(k + 1) % n];
            if (cross2(p[a], p[b], p[c]) * s <= 1e-10f) continue;   // reflex corner
            bool inside = false;
            for (int j : idx) {
                if (j == a || j == b || j == c) continue;
                if (cross2(p[a], p[b], p[j]) * s >= 0.0f && cross2(p[b], p[c], p[j]) * s >= 0.0f && cross2(p[c], p[a], p[j]) * s >= 0.0f) { inside = true; break; }
            }
            if (inside) continue;
            out.insert(out.end(), {a, b, c});
            idx.erase(idx.begin() + static_cast<std::ptrdiff_t>(k));
            clipped = true;
        }
        if (!clipped) break;   // degenerate input: leave the rest open
    }
    if (idx.size() == 3) out.insert(out.end(), {idx[0], idx[1], idx[2]});
    return out;
}

// A closed profile in the (z, y) plane extruded along x from x0 to x1 (both ends capped).
// Corners sharper than 'creaseDeg' get split normals, the others are smooth.
Geo extrude(const std::vector<glm::vec2>& prof, float x0, float x1, float creaseDeg = 40.0f, bool caps = true) {
    Geo g;
    const size_t n = prof.size();
    const float s = signedArea(prof) >= 0.0f ? 1.0f : -1.0f;
    std::vector<glm::vec3> segN(n);
    for (size_t k = 0; k < n; ++k) {
        glm::vec2 d = prof[(k + 1) % n] - prof[k];
        glm::vec2 o = glm::normalize(glm::vec2(d.y, -d.x)) * s;   // outward, (z, y)
        segN[k] = glm::vec3(0.0f, o.y, o.x);
    }
    const float cosCrease = std::cos(glm::radians(creaseDeg));
    auto cornerN = [&](size_t vtx, size_t seg) {   // normal of segment 'seg' at its end 'vtx'
        size_t other = vtx == seg ? (seg + n - 1) % n : (seg + 1) % n;
        if (glm::dot(segN[seg], segN[other]) < cosCrease) return segN[seg];
        return glm::normalize(segN[seg] + segN[other]);
    };
    float arc = 0.0f;
    for (size_t k = 0; k < n; ++k) {
        size_t k1 = (k + 1) % n;
        glm::vec2 p = prof[k], q = prof[k1];
        float len = glm::length(q - p);
        glm::vec3 na = cornerN(k, k), nb = cornerN(k1, k);
        uint32_t a = g.vert({x0, p.y, p.x}, na, {x0, arc}), b = g.vert({x1, p.y, p.x}, na, {x1, arc});
        uint32_t c = g.vert({x1, q.y, q.x}, nb, {x1, arc + len}), d = g.vert({x0, q.y, q.x}, nb, {x0, arc + len});
        g.quad(a, b, c, d);
        arc += len;
    }
    if (caps) {
        std::vector<int> t = triangulate(prof);
        for (float x : {x0, x1}) {
            glm::vec3 nn(x == x0 ? -1.0f : 1.0f, 0.0f, 0.0f);
            uint32_t base = static_cast<uint32_t>(g.v.size());
            for (const glm::vec2& p : prof) g.vert({x, p.y, p.x}, nn, {p.x, p.y});
            for (size_t k = 0; k + 2 < t.size(); k += 3) g.tri(base + t[k], base + t[k + 1], base + t[k + 2]);
        }
    }
    return g;
}

// rounded rectangle in the (z, y) plane
std::vector<glm::vec2> roundedRect(float z0, float z1, float y0, float y1, float r, int seg = 4) {
    std::vector<glm::vec2> p;
    const glm::vec2 c[4] = {{z1 - r, y0 + r}, {z1 - r, y1 - r}, {z0 + r, y1 - r}, {z0 + r, y0 + r}};
    for (int k = 0; k < 4; ++k)
        for (int j = 0; j <= seg; ++j) {
            float a = glm::half_pi<float>() * (k - 1 + j / static_cast<float>(seg));
            p.push_back(c[k] + r * glm::vec2(std::cos(a), std::sin(a)));
        }
    return p;
}

// Torus around the local Z axis; th measured from +Y towards +X (clockwise seen from +Z).
Geo torus(float R, float r, float th0Deg, float th1Deg, int segU, int segV) {
    Geo g;
    for (int u = 0; u <= segU; ++u) {
        float th = glm::radians(glm::mix(th0Deg, th1Deg, u / static_cast<float>(segU)));
        glm::vec3 e(std::sin(th), std::cos(th), 0.0f);
        for (int w = 0; w <= segV; ++w) {
            float ph = glm::two_pi<float>() * w / segV;
            glm::vec3 nrm = std::cos(ph) * e + std::sin(ph) * glm::vec3(0, 0, 1);
            g.vert(R * e + r * nrm, nrm, {u / static_cast<float>(segU) * R * 6.0f, w / static_cast<float>(segV) * 0.1f});
        }
    }
    for (int u = 0; u < segU; ++u)
        for (int w = 0; w < segV; ++w) {
            uint32_t a = u * (segV + 1) + w, b = (u + 1) * (segV + 1) + w;
            g.quad(a, b, b + 1, a + 1);
        }
    return g;
}

// flat quad in the local XY plane facing +Z, uv 0..1
Geo panel(float x0, float y0, float x1, float y1, float z = 0.0f) {
    Geo g;
    const glm::vec3 n(0, 0, 1);
    g.quad(g.vert({x0, y0, z}, n, {0, 0}), g.vert({x1, y0, z}, n, {1, 0}), g.vert({x1, y1, z}, n, {1, 1}), g.vert({x0, y1, z}, n, {0, 1}));
    return g;
}

// disc along +Z (cylinder of the given thickness), centred at c
Geo discZ(const glm::vec3& c, float radius, float thick, int seg = 24) {
    MeshBuilder b;
    b.addCylinder(glm::vec3(0.0f), radius, thick, seg, true);
    Geo g;
    g.append(b, glm::translate(glm::mat4(1.0f), c) * glm::rotate(glm::mat4(1.0f), glm::half_pi<float>(), glm::vec3(1, 0, 0)));
    return g;
}

// Frame of a panel tilted back by 'tiltDeg' so that it faces the driver (who looks along
// +Z): local x = the driver's right (model -X), local y = up the panel, local z = towards
// the driver.
glm::quat facingDriver(float tiltDeg) {
    float t = glm::radians(tiltDeg);
    glm::vec3 right(-1, 0, 0), up(0, std::cos(t), std::sin(t));
    glm::vec3 n = glm::cross(right, up);
    return glm::quat_cast(glm::mat3(right, up, n));
}
glm::mat4 frameMatrix(const glm::vec3& origin, const glm::quat& q) { return glm::translate(glm::mat4(1.0f), origin) * glm::mat4_cast(q); }

MaterialPtr makeMat(const std::string& name, const glm::vec3& color, float rough, float metal = 0.0f) {
    auto m = std::make_shared<Material>();
    m->name = name;
    m->baseColor = glm::vec4(color, 1.0f);
    m->roughness = rough;
    m->metallic = metal;
    return m;
}

// =====================================================================================
// Textures baked on the CPU (instrument faces, digits, lamps, centre screen)
// =====================================================================================

struct Font {
    std::string data;
    stbtt_fontinfo info{};
    bool ok = false;
    bool load() {
        const char* candidates[] = {"C:/Windows/Fonts/bahnschrift.ttf", "C:/Windows/Fonts/segoeuib.ttf", "C:/Windows/Fonts/segoeui.ttf",
                                    "C:/Windows/Fonts/arialbd.ttf", "C:/Windows/Fonts/arial.ttf"};
        for (const char* c : candidates) {
            data.clear();
            if (!paths::readTextFile(c, data) || data.empty()) continue;
            const auto* d = reinterpret_cast<const unsigned char*>(data.data());
            if (stbtt_InitFont(&info, d, stbtt_GetFontOffsetForIndex(d, 0))) { ok = true; return true; }
        }
        return false;
    }
};

// RGB canvas in display (sRGB) values 0..1, top row first
struct Canvas {
    int w, h;
    std::vector<glm::vec3> px;
    Canvas(int w_, int h_, const glm::vec3& bg) : w(w_), h(h_), px(static_cast<size_t>(w_) * h_, bg) {}
    void blend(int x, int y, const glm::vec3& c, float a) {
        if (x < 0 || y < 0 || x >= w || y >= h || a <= 0.0f) return;
        glm::vec3& d = px[static_cast<size_t>(y) * w + x];
        d = glm::mix(d, c, std::min(a, 1.0f));
    }
    // coverage function over a pixel-space box
    template <class F> void shape(float x0, float y0, float x1, float y1, const glm::vec3& c, F cover) {
        int ix0 = std::max(0, static_cast<int>(std::floor(x0))), iy0 = std::max(0, static_cast<int>(std::floor(y0)));
        int ix1 = std::min(w - 1, static_cast<int>(std::ceil(x1))), iy1 = std::min(h - 1, static_cast<int>(std::ceil(y1)));
        for (int y = iy0; y <= iy1; ++y)
            for (int x = ix0; x <= ix1; ++x) blend(x, y, c, std::clamp(cover(x + 0.5f, y + 0.5f), 0.0f, 1.0f));
    }
    void ring(glm::vec2 c, float r, float hw, const glm::vec3& col) {
        shape(c.x - r - hw - 1, c.y - r - hw - 1, c.x + r + hw + 1, c.y + r + hw + 1, col,
              [&](float x, float y) { return hw + 0.5f - std::abs(glm::length(glm::vec2(x, y) - c) - r); });
    }
    void disc(glm::vec2 c, float r, const glm::vec3& col) {
        shape(c.x - r - 1, c.y - r - 1, c.x + r + 1, c.y + r + 1, col, [&](float x, float y) { return r + 0.5f - glm::length(glm::vec2(x, y) - c); });
    }
    void line(glm::vec2 a, glm::vec2 b, float hw, const glm::vec3& col) {
        glm::vec2 lo = glm::min(a, b) - hw - 1.0f, hi = glm::max(a, b) + hw + 1.0f;
        shape(lo.x, lo.y, hi.x, hi.y, col, [&](float x, float y) {
            glm::vec2 p(x, y), ab = b - a;
            float t = std::clamp(glm::dot(p - a, ab) / std::max(glm::dot(ab, ab), 1e-6f), 0.0f, 1.0f);
            return hw + 0.5f - glm::length(p - (a + ab * t));
        });
    }
    // band between radii r0..r1 over the angles a0..a1 (degrees clockwise from 12 o'clock)
    void arc(glm::vec2 c, float r0, float r1, float a0, float a1, const glm::vec3& col) {
        shape(c.x - r1 - 1, c.y - r1 - 1, c.x + r1 + 1, c.y + r1 + 1, col, [&](float x, float y) {
            glm::vec2 d = glm::vec2(x, y) - c;
            float r = glm::length(d), a = glm::degrees(std::atan2(d.x, -d.y));
            float radial = std::min(r - r0, r1 - r) + 0.5f;
            float ang = std::min(a - a0, a1 - a) * glm::radians(1.0f) * r + 0.5f;
            return std::min(radial, ang);
        });
    }
    void roundRect(glm::vec2 c, glm::vec2 half, float rad, float hw, const glm::vec3& col, bool fill) {
        shape(c.x - half.x - hw - 1, c.y - half.y - hw - 1, c.x + half.x + hw + 1, c.y + half.y + hw + 1, col, [&](float x, float y) {
            glm::vec2 q = glm::abs(glm::vec2(x, y) - c) - half + rad;
            float d = glm::length(glm::max(q, 0.0f)) + std::min(std::max(q.x, q.y), 0.0f) - rad;
            return fill ? 0.5f - d : hw + 0.5f - std::abs(d);
        });
    }
    // text centred on (cx, cy) (the cap height is centred vertically)
    void text(const Font& f, const std::string& s, glm::vec2 c, float pxH, const glm::vec3& col, float alpha = 1.0f) {
        if (!f.ok) return;
        float scale = stbtt_ScaleForPixelHeight(&f.info, pxH);
        float width = 0.0f;
        for (size_t k = 0; k < s.size(); ++k) {
            int adv, lsb;
            stbtt_GetCodepointHMetrics(&f.info, s[k], &adv, &lsb);
            width += adv * scale;
            if (k + 1 < s.size()) width += stbtt_GetCodepointKernAdvance(&f.info, s[k], s[k + 1]) * scale;
        }
        int capX0, capY0, capX1, capY1;
        stbtt_GetCodepointBitmapBox(&f.info, 'H', scale, scale, &capX0, &capY0, &capX1, &capY1);
        float baseline = c.y - 0.5f * (capY0 + capY1);
        float x = c.x - 0.5f * width;
        for (size_t k = 0; k < s.size(); ++k) {
            int x0, y0, x1, y1;
            stbtt_GetCodepointBitmapBox(&f.info, s[k], scale, scale, &x0, &y0, &x1, &y1);
            int bw = x1 - x0, bh = y1 - y0;
            if (bw > 0 && bh > 0) {
                std::vector<unsigned char> bmp(static_cast<size_t>(bw) * bh);
                stbtt_MakeCodepointBitmap(&f.info, bmp.data(), bw, bh, bw, scale, scale, s[k]);
                int ox = static_cast<int>(std::lround(x)) + x0, oy = static_cast<int>(std::lround(baseline)) + y0;
                for (int yy = 0; yy < bh; ++yy)
                    for (int xx = 0; xx < bw; ++xx) blend(ox + xx, oy + yy, col, bmp[static_cast<size_t>(yy) * bw + xx] / 255.0f * alpha);
            }
            int adv, lsb;
            stbtt_GetCodepointHMetrics(&f.info, s[k], &adv, &lsb);
            x += adv * scale;
            if (k + 1 < s.size()) x += stbtt_GetCodepointKernAdvance(&f.info, s[k], s[k + 1]) * scale;
        }
    }
    // sRGB colour texture with mip maps (the canvas' top row becomes v = 1)
    TexturePtr upload(const char* name) const {
        std::vector<unsigned char> rgba(static_cast<size_t>(w) * h * 4);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const glm::vec3& c = px[static_cast<size_t>(h - 1 - y) * w + x];
                unsigned char* o = &rgba[(static_cast<size_t>(y) * w + x) * 4];
                for (int k = 0; k < 3; ++k) o[k] = static_cast<unsigned char>(std::lround(std::clamp(c[k], 0.0f, 1.0f) * 255.0f));
                o[3] = 255;
            }
        auto t = std::make_shared<Texture>();
        int levels = 1 + static_cast<int>(std::floor(std::log2(static_cast<float>(std::max(w, h)))));
        glCreateTextures(GL_TEXTURE_2D, 1, &t->id);
        glTextureStorage2D(t->id, levels, GL_SRGB8_ALPHA8, w, h);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTextureSubImage2D(t->id, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
        glGenerateTextureMipmap(t->id);
        glTextureParameteri(t->id, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTextureParameteri(t->id, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTextureParameteri(t->id, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTextureParameteri(t->id, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        setAnisotropy(t->id);
        t->width = w;
        t->height = h;
        t->path = std::string("procedural:") + name;
        t->gpuBytes = static_cast<size_t>(w) * h * 4 * 4 / 3;
        return t;
    }
};

// ---- instrument cluster layout (metres in the cluster plane; x right, y up) ----------
constexpr float kClusterW = 0.32f, kClusterH = 0.12f;
constexpr float kDialX = 0.085f, kDialR = 0.0525f;
constexpr float kPxPerM = 1024.0f / kClusterW;   // face texture 1024 x 384
constexpr float kSweep = 125.0f;                  // needle from -125 to +125 deg
constexpr float kSpeedMax = 320.0f, kRpmMax = 8000.0f, kRedLine = 6500.0f;
const char kGlyphs[] = "0123456789RNDP- ";      // 16 cells of the digit atlas
constexpr float kDigitW = 0.012f, kDigitH = 0.018f, kDigitY = 0.017f;
constexpr float kGearW = 0.0173f, kGearH = 0.026f, kGearY = -0.025f;

glm::vec2 facePx(float x, float y) { return {(x + 0.5f * kClusterW) * kPxPerM, (0.5f * kClusterH - y) * kPxPerM}; }

TexturePtr bakeCluster(const Font& f) {
    Canvas cv(1024, 384, glm::vec3(0.018f, 0.018f, 0.021f));
    const glm::vec3 white(0.94f, 0.94f, 0.92f), grey(0.55f, 0.56f, 0.58f), red(0.90f, 0.08f, 0.04f);
    const float R = kDialR * kPxPerM;
    auto dir = [](float deg) { float a = glm::radians(deg); return glm::vec2(std::sin(a), -std::cos(a)); };
    for (int dial = 0; dial < 2; ++dial) {
        const bool speedo = dial == 0;
        glm::vec2 c = facePx(speedo ? -kDialX : kDialX, 0.0f);
        // face: a soft radial gradient, chrome bezel, a thin inner ring
        for (int y = static_cast<int>(c.y - R); y <= static_cast<int>(c.y + R); ++y)
            for (int x = static_cast<int>(c.x - R); x <= static_cast<int>(c.x + R); ++x) {
                float r = glm::length(glm::vec2(x + 0.5f, y + 0.5f) - c) / R;
                if (r <= 1.0f) cv.blend(x, y, glm::mix(glm::vec3(0.075f, 0.077f, 0.085f), glm::vec3(0.028f, 0.029f, 0.033f), r * r), std::clamp((1.0f - r) * R + 0.5f, 0.0f, 1.0f));
            }
        cv.ring(c, R - 3.0f, 2.6f, glm::vec3(0.62f, 0.63f, 0.66f));
        cv.ring(c, R * 0.60f, 0.9f, glm::vec3(0.22f, 0.23f, 0.25f));
        const float maxV = speedo ? kSpeedMax : kRpmMax / 1000.0f;
        const float minorStep = speedo ? 10.0f : 0.25f, majorStep = speedo ? 20.0f : 1.0f, labelStep = speedo ? 40.0f : 1.0f;
        if (!speedo) cv.arc(c, R - 21.0f, R - 9.0f, -kSweep + 2.0f * kSweep * (kRedLine / kRpmMax), kSweep, red);
        for (float v = 0.0f; v <= maxV + 1e-3f; v += minorStep) {
            float a = -kSweep + 2.0f * kSweep * v / maxV;
            bool major = std::fmod(v + 1e-3f, majorStep) < 2e-3f;
            bool redZone = !speedo && v * 1000.0f >= kRedLine - 1.0f;
            glm::vec3 col = redZone ? glm::vec3(1.0f, 0.25f, 0.18f) : (major ? white : grey);
            cv.line(c + dir(a) * (major ? R - 31.0f : R - 22.0f), c + dir(a) * (R - 9.0f), major ? 2.4f : 1.2f, col);
            if (std::fmod(v + 1e-3f, labelStep) < 2e-3f) {
                char b[8];
                std::snprintf(b, sizeof(b), "%d", static_cast<int>(std::lround(v)));
                cv.text(f, b, c + dir(a) * (R - 52.0f), speedo ? 25.0f : 29.0f, redZone ? glm::vec3(1.0f, 0.3f, 0.22f) : white);
            }
        }
        cv.text(f, speedo ? "km/h" : "x1000 rpm", c + glm::vec2(0.0f, 40.0f), 15.0f, grey);
    }
    // centre column: digital speed (digits are separate quads), its unit, the gear frame
    cv.text(f, "km/h", facePx(0.0f, kDigitY - 0.5f * kDigitH - 0.0045f), 15.0f, grey);
    cv.roundRect(facePx(0.0f, kGearY), glm::vec2(0.0125f, 0.0168f) * kPxPerM, 8.0f, 1.3f, glm::vec3(0.36f, 0.37f, 0.40f), false);
    cv.line(facePx(-0.026f, 0.031f), facePx(0.026f, 0.031f), 0.8f, glm::vec3(0.25f, 0.26f, 0.28f));
    return cv.upload("cluster");
}

TexturePtr bakeGlyphs(const Font& f) {
    Canvas cv(1024, 96, glm::vec3(0.0f));
    for (int k = 0; k < 16; ++k) {
        char s[2] = {kGlyphs[k], 0};
        if (s[0] != ' ') cv.text(f, s, glm::vec2(k * 64.0f + 32.0f, 48.0f), 88.0f, glm::vec3(1.0f));
    }
    return cv.upload("cluster digits");
}

TexturePtr bakeLamps(const Font& f) {
    Canvas cv(128, 64, glm::vec3(0.0f));
    // cell 0: dipped-beam lamp (green): a "D" lens and four beams slanting down to the right
    const glm::vec3 green(0.15f, 1.0f, 0.3f), red(1.0f, 0.12f, 0.08f);
    const glm::vec2 c(34.0f, 32.0f);
    cv.arc(c, 12.5f, 17.5f, 0.0f, 180.0f, green);
    cv.line({c.x, c.y - 15.0f}, {c.x, c.y + 15.0f}, 2.5f, green);
    for (int k = 0; k < 4; ++k) cv.line({6.0f, 24.0f + 7.3f * k}, {25.0f, 21.0f + 7.3f * k}, 2.0f, green);
    // cell 1: parking brake "(P)" (red)
    cv.ring({96.0f, 32.0f}, 21.0f, 2.6f, red);
    cv.text(f, "P", {96.0f, 32.0f}, 30.0f, red);
    return cv.upload("cluster lamps");
}

TexturePtr bakeScreen(const Font& f) {
    Canvas cv(768, 288, glm::vec3(0.0f));
    for (int y = 0; y < cv.h; ++y)
        for (int x = 0; x < cv.w; ++x) cv.px[static_cast<size_t>(y) * cv.w + x] = glm::mix(glm::vec3(0.035f, 0.05f, 0.08f), glm::vec3(0.01f, 0.012f, 0.02f), y / static_cast<float>(cv.h));
    const glm::vec3 white(0.92f, 0.93f, 0.95f), dim(0.55f, 0.58f, 0.64f), accent(0.95f, 0.72f, 0.38f);
    cv.text(f, "SMART VILLA", {150.0f, 34.0f}, 26.0f, white);
    cv.line({30.0f, 62.0f}, {738.0f, 62.0f}, 0.8f, glm::vec3(0.2f, 0.22f, 0.27f));
    const char* tiles[4] = {"Gate", "Garage", "Lights", "Music"};
    const char* keys[4] = {"R", "R", "L", "1-4"};
    for (int k = 0; k < 4; ++k) {
        glm::vec2 c(30.0f + 88.0f + k * 177.0f, 170.0f);
        cv.roundRect(c, {80.0f, 78.0f}, 12.0f, 0.0f, glm::vec3(0.075f, 0.085f, 0.11f), true);
        cv.roundRect(c, {80.0f, 78.0f}, 12.0f, 1.0f, glm::vec3(0.18f, 0.2f, 0.26f), false);
        cv.disc(c + glm::vec2(0.0f, -22.0f), 18.0f, k == 3 ? accent : glm::vec3(0.30f, 0.55f, 0.85f));
        cv.text(f, tiles[k], c + glm::vec2(0.0f, 24.0f), 24.0f, white);
        cv.text(f, keys[k], c + glm::vec2(0.0f, 54.0f), 16.0f, dim);
    }
    return cv.upload("centre screen");
}

} // namespace

// =====================================================================================
// Build
// =====================================================================================
bool CarCockpit::build(SceneNode* car, TextureCache* textures) {
    if (!car) return false;
    Font font;
    if (!font.load()) LOG_WARN("cockpit: no system font, instrument numbers left blank");

    // ---- materials ----------------------------------------------------------------
    auto leather = makeMat("cockpit_leather_black", {0.025f, 0.024f, 0.023f}, 0.70f);
    auto saddle = makeMat("cockpit_leather_saddle", {0.20f, 0.075f, 0.032f}, 0.55f);
    saddle->sheenColor = glm::vec3(0.04f, 0.025f, 0.015f);
    saddle->sheenRoughness = 0.5f;
    auto dash = makeMat("cockpit_dash", {0.026f, 0.026f, 0.028f}, 0.90f);   // soft-touch, matt (no windscreen glare)
    auto piano = makeMat("cockpit_piano_black", {0.012f, 0.012f, 0.013f}, 0.10f);
    piano->clearcoat = 1.0f;
    auto alu = makeMat("cockpit_titanium", {0.30f, 0.30f, 0.32f}, 0.38f, 1.0f);   // dark satin metal trim
    auto carpet = makeMat("cockpit_carpet", {0.022f, 0.022f, 0.024f}, 0.95f);
    auto headliner = makeMat("cockpit_headliner", {0.045f, 0.044f, 0.043f}, 0.92f);   // Phase 8.4: darker (it glared grey through the roof glass)
    auto stitch = makeMat("cockpit_rim_marker", {0.55f, 0.04f, 0.03f}, 0.5f);
    auto mirror = makeMat("cockpit_mirror", {0.42f, 0.43f, 0.45f}, 0.04f, 1.0f);
    // Sky visibility: the roof, pillars and doors hide most of the sky from the cabin, so its
    // ambient (diffuse and specular image-based light) is scaled by a constant per material
    // (a 1x1 black occlusion map at strength 1 - visibility; the sun stays the shadow map's).
    const TexturePtr black = Canvas(1, 1, glm::vec3(0.0f)).upload("cabin occlusion");
    auto sky = [&](const MaterialPtr& m, float visibility) {
        m->occlusionMap = black;
        m->occlusionStrength = 1.0f - visibility;
    };
    sky(leather, 0.40f); sky(saddle, 0.40f); sky(dash, 0.30f); sky(piano, 0.35f); sky(alu, 0.35f);
    sky(carpet, 0.18f); sky(headliner, 0.30f); sky(stitch, 0.45f); sky(mirror, 0.40f);

    // Phase 8.4: real leather grain (Poly Haven leather_white normal + roughness, tiled at
    // ~0.35 m) on the leather, the saddle-brown hide and the soft-touch dash, and the parts
    // modelled in Blender. Microfibre grips (matt, with a velvet sheen), a carbon-weave flat
    // bottom, brighter satin aluminium and polished chrome for the wheel and the vents.
    auto microfibre = makeMat("cockpit_microfibre", {0.030f, 0.030f, 0.031f}, 0.92f);
    microfibre->sheenColor = glm::vec3(0.06f);
    microfibre->sheenRoughness = 0.6f;
    auto carbon = makeMat("cockpit_carbon", {0.035f, 0.036f, 0.040f}, 0.35f);
    carbon->clearcoat = 1.0f;
    carbon->clearcoatRoughness = 0.05f;
    auto satin = makeMat("cockpit_satin_alu", {0.62f, 0.62f, 0.64f}, 0.30f, 1.0f);
    auto chrome = makeMat("cockpit_chrome", {0.85f, 0.86f, 0.88f}, 0.08f, 1.0f);
    auto smoked = makeMat("cockpit_dark_chrome", {0.13f, 0.13f, 0.14f}, 0.30f, 1.0f);
    auto touchPad = makeMat("cockpit_touch_pad", {0.014f, 0.014f, 0.016f}, 0.38f);   // satin black glass: no sky-white rectangles
    auto ventDark = makeMat("cockpit_vent_throat", {0.008f, 0.008f, 0.009f}, 0.7f);
    auto mirrorGlass = makeMat("cockpit_mirror_glass", {0.20f, 0.21f, 0.23f}, 0.02f, 1.0f);   // auto-dimming glass: a dark, slightly blue reflection
    sky(microfibre, 0.40f); sky(carbon, 0.40f); sky(satin, 0.40f); sky(chrome, 0.40f); sky(smoked, 0.30f); sky(touchPad, 0.30f);
    sky(ventDark, 0.15f); sky(mirrorGlass, 0.45f);
    {   // carbon twill weave, 4 x 4 tows per tile (tile = 16 mm)
        Canvas cw(64, 64, glm::vec3(0.0f));
        for (int y = 0; y < 64; ++y)
            for (int x = 0; x < 64; ++x) {
                int tx = x / 16, ty = y / 16;
                bool warp = ((tx + ty) & 3) < 2;
                float u = (warp ? (x % 16) : (y % 16)) / 15.0f;
                float shade = 0.55f + 0.45f * std::sin(u * glm::pi<float>());
                cw.px[static_cast<size_t>(y) * 64 + x] = glm::vec3(warp ? 0.85f * shade : 1.0f * shade);
            }
        carbon->albedoMap = cw.upload("carbon weave");
        glTextureParameteri(carbon->albedoMap->id, GL_TEXTURE_WRAP_S, GL_REPEAT);
        glTextureParameteri(carbon->albedoMap->id, GL_TEXTURE_WRAP_T, GL_REPEAT);
        carbon->uvScale = glm::vec2(1.0f / 0.016f);
    }
    if (textures) {
        TexturePtr grainN = textures->request(paths::asset("textures/leather_white/leather_white_nor_gl_2k.jpg"), TexUsage::Normal);
        TexturePtr grainR = textures->request(paths::asset("textures/leather_white/leather_white_rough_2k.jpg"), TexUsage::Single);
        textures->flush();
        for (const MaterialPtr& m : {leather, saddle, dash}) {
            if (!grainN || !grainR) break;
            m->normalMap = grainN;
            m->roughnessMap = grainR;
            m->uvScale = glm::vec2(1.0f / 0.35f);
            m->normalScale = m == dash ? 0.35f : 0.7f;
            m->roughness = std::min(1.0f, m->roughness * 1.25f);   // the map averages ~0.6-0.7
        }
    }
    // a model from assets/models/car_cabin with the cabin's materials assigned by name (sw_*)
    auto part = [&](const char* file) -> std::unique_ptr<SceneNode> {
        if (!textures) return nullptr;
        auto m = loadModel(paths::asset(std::string("models/car_cabin/") + file), *textures);
        if (!m) return nullptr;
        std::function<void(SceneNode*)> walk = [&](SceneNode* n) {
            for (MeshDraw& d : n->draws()) {
                const std::string nm = d.material ? d.material->name : "";
                d.material = nm == "sw_leather" ? leather : nm == "sw_leather_perforated" ? microfibre : nm == "sw_carbon" ? carbon
                           : nm == "sw_alu" ? satin : nm == "sw_piano" ? piano : nm == "sw_badge" || nm == "sw_chrome" ? chrome
                           : nm == "sw_chrome_dark" ? smoked : nm == "sw_pad" ? touchPad : nm == "sw_vent_dark" ? ventDark : nm == "sw_mirror_glass" ? mirrorGlass : dash;
            }
            for (auto& ch : n->children()) walk(ch.get());
        };
        walk(m.get());
        return m;
    };

    m_root = car->addChild("cockpit");
    std::map<Material*, std::pair<MaterialPtr, Geo>> stat;   // static cabin geometry, one mesh per material
    auto put = [&](const MaterialPtr& m) -> Geo& { auto& e = stat[m.get()]; e.first = m; return e.second; };

    // ---- dashboard ------------------------------------------------------------------
    // profiles in (z, y). The driver's section has a hooded recess for the cluster, whose
    // back wall is the cluster plane (tilted 15 deg back, centre (0.37, 0.88, 0.80)).
    const float tilt = 15.0f;
    const glm::quat clusterQ = facingDriver(tilt);
    const glm::vec3 clusterC(kEyeX, 0.875f, 0.80f);
    auto onCluster = [&](float ly, float back) {   // a point of the cluster plane, as (z, y)
        glm::vec3 p = clusterC + clusterQ * glm::vec3(0.0f, ly, -back);
        return glm::vec2(p.z, p.y);
    };
    const std::vector<glm::vec2> fullDash = {{1.05f, 0.50f}, {1.05f, 0.955f}, {1.00f, 0.972f}, {0.88f, 0.968f}, {0.77f, 0.955f},
                                             {0.72f, 0.935f}, {0.70f, 0.905f}, {0.695f, 0.86f}, {0.70f, 0.72f}, {0.74f, 0.62f},
                                             {0.80f, 0.55f}, {0.88f, 0.51f}};
    const std::vector<glm::vec2> binnacle = {{1.05f, 0.50f}, {1.05f, 0.96f}, {1.00f, 0.978f}, {0.90f, 0.990f}, {0.76f, 0.996f},
                                             {0.705f, 0.986f}, {0.695f, 0.966f}, {0.75f, 0.958f}, onCluster(0.068f, 0.004f),
                                             onCluster(-0.068f, 0.004f), {0.70f, 0.80f}, {0.695f, 0.78f}, {0.70f, 0.72f},
                                             {0.74f, 0.62f}, {0.80f, 0.55f}, {0.88f, 0.51f}};
    put(dash).append(extrude(fullDash, -0.84f, 0.16f, 35.0f));
    put(dash).append(extrude(binnacle, 0.16f, 0.58f, 35.0f));
    put(dash).append(extrude(fullDash, 0.58f, 0.84f, 35.0f));
    // trim strips across the dash face (aluminium on the passenger side, piano black at the driver's knee)
    put(alu).box({-0.80f, 0.796f, 0.692f}, {0.14f, 0.808f, 0.70f});
    put(piano).box({-0.80f, 0.812f, 0.693f}, {-0.16f, 0.862f, 0.699f});
    put(piano).box({0.60f, 0.80f, 0.692f}, {0.80f, 0.86f, 0.70f});
    // centre air vents (two) and the outer vent by the driver's door
    if (auto first = part("vent.glb")) {
        // Phase 8.4: four round turbine vents across the centre of the dash (below the screen)
        // and one at each end, set into the dash face (it faces the cabin at z ~0.70)
        int k = 0;
        for (glm::vec3 at : {glm::vec3(-0.115f, 0.752f, 0.698f), glm::vec3(-0.038f, 0.752f, 0.698f), glm::vec3(0.038f, 0.752f, 0.698f),
                             glm::vec3(0.115f, 0.752f, 0.698f), glm::vec3(0.735f, 0.842f, 0.700f), glm::vec3(-0.735f, 0.842f, 0.700f)}) {
            SceneNode* v = m_root->addChild("cockpit.vent" + std::to_string(k));
            v->transform.position = at;
            v->transform.rotation = facingDriver(0.0f);
            v->addChild(k++ == 0 ? std::move(first) : part("vent.glb"));
        }
    } else {
        for (float x0 : {-0.125f, 0.005f}) {
            put(piano).box({x0, 0.735f, 0.688f}, {x0 + 0.12f, 0.775f, 0.70f});
            for (int k = 0; k < 3; ++k) put(alu).box({x0 + 0.004f, 0.744f + k * 0.011f, 0.686f}, {x0 + 0.116f, 0.747f + k * 0.011f, 0.688f});
        }
        put(piano).box({0.64f, 0.875f, 0.70f}, {0.78f, 0.91f, 0.716f});
    }
    // ambient LED strips (interior lights): a thin light line along the dash trim, under the
    // dash lip (lights the footwells) and on both sides of the centre console
    m_ambientMat = makeMat("cockpit_ambient_led", glm::vec3(0.02f), 0.40f);
    m_ambientMat->emissive = ambientColor();
    m_ambientMat->emissiveIntensity = 0.0f;
    m_ambientMat->castShadow = false;
    put(m_ambientMat).box({-0.80f, 0.8080f, 0.6895f}, {0.14f, 0.8115f, 0.700f});
    put(m_ambientMat).box({0.60f, 0.7955f, 0.6895f}, {0.80f, 0.7990f, 0.700f});
    for (float s : {1.0f, -1.0f}) {
        put(m_ambientMat).box({s > 0 ? 0.16f : -0.80f, 0.503f, 0.86f}, {s > 0 ? 0.80f : -0.16f, 0.507f, 0.88f});
        put(m_ambientMat).box({s > 0 ? 0.1295f : -0.1335f, 0.555f, -0.50f}, {s > 0 ? 0.1335f : -0.1295f, 0.560f, 0.10f});
    }
    // firewall and floor (hide the engine bay and the wheels) and the transmission tunnel
    put(carpet).box({-0.86f, 0.26f, 1.04f}, {0.86f, 0.96f, 1.07f});
    put(carpet).box({-0.86f, 0.26f, -1.30f}, {0.86f, 0.29f, 1.06f});
    // centre console: from the dash down and back between the seats, arm rest at the rear
    const std::vector<glm::vec2> console = {{0.80f, 0.29f}, {0.80f, 0.56f}, {0.70f, 0.66f}, {0.62f, 0.66f}, {0.45f, 0.60f},
                                            {0.10f, 0.58f}, {-0.05f, 0.62f}, {-0.55f, 0.63f}, {-0.58f, 0.60f}, {-0.58f, 0.29f}};
    put(dash).append(extrude(console, -0.13f, 0.13f, 30.0f));
    put(piano).box({-0.10f, 0.0f, -0.17f}, {0.10f, 0.006f, 0.17f},                  // touch pad panel on the sloping top
                   glm::translate(glm::mat4(1.0f), {0.0f, 0.590f, 0.275f}) * glm::rotate(glm::mat4(1.0f), std::atan2(-0.02f, 0.35f), glm::vec3(1, 0, 0)));
    put(alu).box({-0.025f, 0.583f, 0.12f}, {0.025f, 0.612f, 0.20f});              // controller knob
    put(saddle).box({-0.12f, 0.615f, -0.55f}, {0.12f, 0.655f, -0.06f});          // arm rest cushion

    // ---- door cards and the rear wheel arches (both sides) -----------------------------
    for (float s : {1.0f, -1.0f}) {
        auto X = [s](float a, float b) { return s > 0 ? glm::vec2(a, b) : glm::vec2(-b, -a); };
        auto bx = [&](const MaterialPtr& m, float xa, float xb, float y0, float y1, float z0, float z1) {
            glm::vec2 xr = X(xa, xb);
            put(m).box({xr.x, y0, z0}, {xr.y, y1, z1});
        };
        for (int door = 0; door < 2; ++door) {
            float z0 = door == 0 ? -0.22f : -0.95f, z1 = door == 0 ? 0.92f : -0.26f;
            bx(dash, 0.82f, 0.865f, 0.29f, 0.975f, z0, z1);                    // panel
            bx(leather, 0.80f, 0.865f, 0.975f, 1.0f, z0, z1);                  // window sill
            bx(saddle, 0.815f, 0.83f, 0.70f, 0.90f, z0 + 0.06f, z1 - 0.10f);    // leather insert
            bx(alu, 0.812f, 0.82f, 0.905f, 0.915f, z0 + 0.04f, z1 - 0.06f);     // trim line
            bx(m_ambientMat, 0.8085f, 0.815f, 0.899f, 0.9025f, z0 + 0.04f, z1 - 0.06f);   // ambient LED under it
            bx(leather, 0.745f, 0.82f, 0.60f, 0.655f, z0 + 0.05f, door == 0 ? 0.40f : z1 - 0.10f);   // arm rest
            bx(carpet, 0.80f, 0.865f, 0.29f, 0.42f, z0, z1);                    // kick panel
        }
        bx(dash, 0.62f, 0.865f, 0.29f, 0.78f, -1.75f, -0.96f);                // rear wheel arch
        bx(dash, 0.80f, 0.865f, 0.29f, 0.975f, -0.27f, -0.21f);              // B-pillar foot
    }

    // ---- seats ----------------------------------------------------------------------------
    // Phase 8.4: sport buckets (BlenderKit "Sports car seat" by Pierre-Louis Baril, carbon
    // shell, leather / microfibre pads; its own baked PBR maps), when the model is there
    auto seatModel = [&]() -> std::unique_ptr<SceneNode> {
        auto m = textures ? loadModel(paths::asset("models/car_cabin/sports_seat.glb"), *textures) : nullptr;
        // the back pad's baked colour map reads as dark blotches at cabin distance: plain
        // black microfibre there (the carbon shell and the bolsters keep their own maps)
        std::function<void(SceneNode*)> walk = [&](SceneNode* n) {
            for (MeshDraw& d : n->draws())
                if (d.material && d.material->name.find("Dorsal") != std::string::npos) d.material = microfibre;
            for (auto& ch : n->children()) walk(ch.get());
        };
        if (m) walk(m.get());
        return m;
    };
    if (auto first = seatModel()) {
        for (float xc : {kEyeX + 0.02f, -kEyeX - 0.02f}) {
            SceneNode* n = (xc > 0.0f ? (m_driverSeat = m_root->addChild("cockpit.driverSeat")) : m_root->addChild("cockpit.passengerSeat"));
            n->transform.position = {xc, 0.285f, -0.36f};
            n->transform.scale = glm::vec3(1.05f);
            n->addChild(xc > 0.0f ? std::move(first) : seatModel());
        }
    } else
    for (float xc : {kEyeX, -kEyeX}) {
        put(saddle).append(extrude(roundedRect(-0.26f, 0.24f, 0.30f, 0.445f, 0.04f), xc - 0.20f, xc + 0.20f, 50.0f));
        for (float sx : {-1.0f, 1.0f})   // cushion bolsters
            put(leather).append(extrude(roundedRect(-0.26f, 0.24f, 0.30f, 0.48f, 0.04f), xc + sx * 0.20f - 0.03f, xc + sx * 0.20f + 0.03f, 50.0f));
        // backrest, bolsters, head rest: the driver's in a node of its own (see setDriverSeatVisible)
        const glm::mat4 back = glm::translate(glm::mat4(1.0f), {0.0f, 0.42f, -0.22f}) * glm::rotate(glm::mat4(1.0f), glm::radians(-14.0f), glm::vec3(1, 0, 0));
        Geo sBack, sBolster, sPost;
        sBack.append(extrude(roundedRect(-0.07f, 0.05f, 0.0f, 0.64f, 0.04f), xc - 0.21f, xc + 0.21f, 50.0f), back);
        for (float sx : {-1.0f, 1.0f})
            sBolster.append(extrude(roundedRect(-0.07f, 0.10f, 0.04f, 0.58f, 0.035f), xc + sx * 0.215f - 0.035f, xc + sx * 0.215f + 0.035f, 50.0f), back);
        sBolster.append(extrude(roundedRect(-0.03f, 0.08f, 0.68f, 0.88f, 0.045f), xc - 0.13f, xc + 0.13f, 50.0f), back);   // head rest
        sPost.box({xc - 0.012f, 0.64f, -0.02f}, {xc + 0.012f, 0.68f, 0.0f}, back);                                         // head rest posts
        if (xc > 0.0f) {
            m_driverSeat = m_root->addChild("cockpit.driverSeat");
            m_driverSeat->addMesh(sBack.mesh(), saddle);
            m_driverSeat->addMesh(sBolster.mesh(), leather);
            m_driverSeat->addMesh(sPost.mesh(), alu);
        } else {
            put(saddle).append(sBack);
            put(leather).append(sBolster);
            put(alu).append(sPost);
        }
    }
    // rear bench, its backrest and the parcel shelf (visible through the rear window)
    put(saddle).append(extrude(roundedRect(-1.24f, -0.70f, 0.29f, 0.46f, 0.045f), -0.62f, 0.62f, 50.0f));
    const glm::mat4 rearBack = glm::translate(glm::mat4(1.0f), {0.0f, 0.44f, -1.24f}) * glm::rotate(glm::mat4(1.0f), glm::radians(-22.0f), glm::vec3(1, 0, 0));
    put(saddle).append(extrude(roundedRect(-0.13f, 0.0f, 0.0f, 0.58f, 0.045f), -0.62f, 0.62f, 50.0f), rearBack);
    put(carpet).box({-0.64f, 0.965f, -2.02f}, {0.64f, 0.985f, -1.42f});

    // ---- headliner around the glass roof panel, roof rails, rear-view mirror ---------------
    put(headliner).box({-0.60f, 1.300f, 0.11f}, {0.60f, 1.315f, 0.27f});
    put(headliner).box({-0.60f, 1.300f, -1.28f}, {0.60f, 1.315f, -0.41f});
    for (float s : {1.0f, -1.0f}) {
        put(headliner).box({s > 0 ? 0.44f : -0.60f, 1.300f, -0.41f}, {s > 0 ? 0.60f : -0.44f, 1.315f, 0.11f});
        // roof rail: from the headliner edge down to the top of the side glass
        glm::mat4 rail = glm::translate(glm::mat4(1.0f), {s * 0.60f, 1.307f, 0.0f}) * glm::rotate(glm::mat4(1.0f), glm::radians(s * -28.0f), glm::vec3(0, 0, 1));
        put(headliner).box({s > 0 ? 0.0f : -0.15f, -0.008f, -1.28f}, {s > 0 ? 0.15f : 0.0f, 0.006f, 0.27f}, rail);
    }
    // map lamps (front, either side of the mirror) and the dome lamp (rear) in the headliner
    m_domeMat = makeMat("cockpit_dome_lens", glm::vec3(0.10f), 0.45f);   // frosted, dark grey when off
    m_domeMat->emissive = glm::vec3(1.0f, 0.80f, 0.58f);
    m_domeMat->emissiveIntensity = 0.0f;
    m_domeMat->castShadow = false;
    put(piano).box({-0.40f, 1.294f, 0.13f}, {0.40f, 1.300f, 0.25f});                 // console in the headliner
    for (float s : {1.0f, -1.0f})   // a map lamp over each front seat
        put(m_domeMat).box({s > 0 ? 0.24f : -0.36f, 1.291f, 0.15f}, {s > 0 ? 0.36f : -0.24f, 1.294f, 0.23f});
    put(m_domeMat).box({-0.08f, 1.296f, -0.54f}, {0.08f, 1.300f, -0.48f});
    if (auto mr = part("mirror.glb")) {   // Phase 8.4: frameless, rounded, hanging from the sensor cover
        SceneNode* n = m_root->addChild("cockpit.mirror");
        n->transform.position = {0.0f, 1.205f, 0.455f};
        n->transform.rotation = glm::angleAxis(glm::radians(-9.0f), glm::vec3(0, 1, 0)) * facingDriver(4.0f);   // angled to the driver
        n->addChild(std::move(mr));
    } else {
        glm::mat4 mm = frameMatrix({0.0f, 1.235f, 0.47f}, facingDriver(6.0f));
        put(piano).box({-0.13f, -0.034f, -0.025f}, {0.13f, 0.034f, 0.0f}, mm);
        put(mirror).box({-0.122f, -0.027f, 0.0f}, {0.122f, 0.027f, 0.002f}, mm);
        put(piano).box({-0.01f, 0.03f, -0.03f}, {0.01f, 0.08f, -0.01f}, mm);      // stem to the glass
    }

    // ---- centre screen ------------------------------------------------------------------
    {
        SceneNode* scr = m_root->addChild("cockpit.screen");
        scr->transform.position = {-0.01f, 0.83f, 0.682f};
        scr->transform.rotation = facingDriver(12.0f);
        Geo bez;
        bez.box({-0.135f, -0.055f, -0.014f}, {0.135f, 0.055f, 0.0f});
        scr->addMesh(bez.mesh(), piano);
        m_screen = makeMat("cockpit_screen", glm::vec3(0.02f), 0.08f);
        m_screen->albedoMap = bakeScreen(font);
        m_screen->emissiveMap = m_screen->albedoMap;
        m_screen->emissive = glm::vec3(1.0f);
        m_screen->clearcoat = 1.0f;
        m_screen->castShadow = false;
        sky(m_screen, 0.40f);
        scr->addMesh(panel(-0.128f, -0.048f, 0.128f, 0.048f, 0.0008f).mesh(), m_screen);
    }

    // ---- steering column and wheel --------------------------------------------------------
    {
        SceneNode* column = m_root->addChild("cockpit.column");
        m_column = column;
        column->transform.position = {kEyeX, kColumnY, 0.44f};
        column->transform.rotation = facingDriver(22.0f);
        Geo shroud;
        shroud.box({-0.045f, -0.065f, -0.30f}, {0.045f, 0.035f, -0.045f});
        for (float sx : {-1.0f, 1.0f})   // stalks
            shroud.box({sx > 0 ? 0.045f : -0.115f, -0.008f, -0.075f}, {sx > 0 ? 0.115f : -0.045f, 0.004f, -0.062f});
        column->addMesh(shroud.mesh(), dash);

        m_rim = column->addChild("cockpit.rim");   // turns about the column axis (local z)
        if (auto wheel = part("steering_wheel.glb")) {   // Phase 8.4: the wheel modelled in Blender
            m_rim->addChild(std::move(wheel));
        } else {
        Geo rim = torus(0.185f, 0.0175f, 0.0f, 360.0f, 72, 14);
        m_rim->addMesh(rim.mesh(), leather);
        m_rim->addMesh(torus(0.185f, 0.0182f, -4.5f, 4.5f, 6, 14).mesh(), stitch);   // 12 o'clock marker
        Geo spokes, trim, pads;
        for (float sx : {-1.0f, 1.0f}) {
            auto X = [sx](float a, float b) { return sx > 0 ? glm::vec2(a, b) : glm::vec2(-b, -a); };
            glm::vec2 xr = X(0.060f, 0.172f);
            // side spoke: a tapered leather arm (profile in z, y) with a satin trim line and a touch pad
            spokes.append(extrude(roundedRect(-0.012f, 0.010f, -0.034f, 0.006f, 0.008f, 3), xr.x, xr.y, 50.0f));
            glm::vec2 tr = X(0.068f, 0.166f);
            trim.box({tr.x, -0.031f, 0.008f}, {tr.y, -0.027f, 0.0115f});
            glm::vec2 pr = X(0.078f, 0.128f);
            pads.box({pr.x, -0.022f, 0.009f}, {pr.y, 0.001f, 0.0125f});
            // twin lower spokes
            spokes.box({sx * 0.011f - 0.008f, -0.172f, -0.012f}, {sx * 0.011f + 0.008f, -0.055f, 0.006f});
            // shift paddles behind the rim at 3 and 9 o'clock
            glm::vec2 pd = X(0.125f, 0.215f);
            trim.box({pd.x, -0.012f, -0.040f}, {pd.y, 0.034f, -0.035f});
        }
        // hub: a rounded pad (profile in (z, y) extruded along x: the hub's own frame), a plain badge
        Geo hub = extrude(roundedRect(-0.030f, 0.040f, -0.062f, 0.046f, 0.024f, 6), -0.068f, 0.068f, 50.0f);
        m_rim->addMesh(hub.mesh(), leather);
        m_rim->addMesh(spokes.mesh(), leather);
        m_rim->addMesh(pads.mesh(), piano);
        m_rim->addMesh(trim.mesh(), alu);
        m_rim->addMesh(discZ({0.0f, -0.008f, 0.040f}, 0.011f, 0.0025f).mesh(), alu);
        }
    }

    // ---- instrument cluster -----------------------------------------------------------------
    {
        SceneNode* cl = m_root->addChild("cockpit.cluster");
        cl->transform.position = clusterC;
        cl->transform.rotation = clusterQ;
        m_face = makeMat("cockpit_cluster_face", glm::vec3(0.6f), 0.35f);
        m_face->albedoMap = bakeCluster(font);
        m_face->emissiveMap = m_face->albedoMap;
        m_face->emissive = glm::vec3(1.0f);
        m_face->castShadow = false;
        sky(m_face, 0.35f);
        cl->addMesh(panel(-0.5f * kClusterW, -0.5f * kClusterH, 0.5f * kClusterW, 0.5f * kClusterH).mesh(), m_face);
        // needles: a tapered blade with a short tail, pivoting at each dial centre
        m_needle = makeMat("cockpit_needle", {0.9f, 0.25f, 0.06f}, 0.4f);
        m_needle->emissive = glm::vec3(1.0f, 0.22f, 0.04f);
        m_needle->castShadow = false;
        Geo blade;
        {
            const glm::vec3 n(0, 0, 1);
            blade.quad(blade.vert({-0.0019f, -0.011f, 0.0f}, n, {0, 0}), blade.vert({0.0019f, -0.011f, 0.0f}, n, {1, 0}),
                       blade.vert({0.0007f, kDialR - 0.006f, 0.0f}, n, {1, 1}), blade.vert({-0.0007f, kDialR - 0.006f, 0.0f}, n, {0, 1}));
        }
        auto bladeMesh = blade.mesh();
        auto capMesh = discZ({0.0f, 0.0f, 0.0f}, 0.0068f, 0.0035f, 20).mesh();
        for (int k = 0; k < 2; ++k) {
            SceneNode* nd = cl->addChild(k == 0 ? "cockpit.needle.speed" : "cockpit.needle.rpm");
            nd->transform.position = {k == 0 ? -kDialX : kDialX, 0.0f, 0.0025f};
            nd->addMesh(bladeMesh, m_needle);
            SceneNode* cap = cl->addChild("cockpit.needle.cap");
            cap->transform.position = {k == 0 ? -kDialX : kDialX, 0.0f, 0.003f};
            cap->addMesh(capMesh, piano);
            (k == 0 ? m_speedNeedle : m_tachNeedle) = nd;
        }
        // digit cells: one quad each, its material picks the glyph in the atlas (uv offset)
        auto atlas = bakeGlyphs(font);
        auto glyphMat = [&](const char* name) {
            auto m = makeMat(name, glm::vec3(0.0f), 0.5f);
            m->albedoMap = atlas;
            m->emissiveMap = atlas;
            m->emissive = glm::vec3(1.0f);
            m->uvScale = glm::vec2(1.0f / 16.0f, 1.0f);
            m->castShadow = false;
            return m;
        };
        for (int k = 0; k < 3; ++k) {
            m_digitMat[k] = glyphMat("cockpit_digit");
            m_digit[k] = cl->addChild("cockpit.digit");
            m_digit[k]->transform.position = {(k - 1) * (kDigitW + 0.0005f), kDigitY, 0.0008f};
            m_digit[k]->addMesh(panel(-0.5f * kDigitW, -0.5f * kDigitH, 0.5f * kDigitW, 0.5f * kDigitH).mesh(), m_digitMat[k]);
        }
        m_gearMat = glyphMat("cockpit_gear");
        m_gearMat->emissive = glm::vec3(1.0f, 0.78f, 0.5f);
        m_gear = cl->addChild("cockpit.gear");
        m_gear->transform.position = {0.0f, kGearY, 0.0008f};
        m_gear->addMesh(panel(-0.5f * kGearW, -0.5f * kGearH, 0.5f * kGearW, 0.5f * kGearH).mesh(), m_gearMat);
        // warning lamps in the lower gap of each dial
        auto lamps = bakeLamps(font);
        for (int k = 0; k < 2; ++k) {
            auto m = makeMat("cockpit_lamp", glm::vec3(0.0f), 0.5f);
            m->albedoMap = lamps;
            m->emissiveMap = lamps;
            m->emissive = glm::vec3(1.0f);
            m->uvScale = glm::vec2(0.5f, 1.0f);
            m->uvOffset = glm::vec2(0.5f * k, 0.0f);
            m->castShadow = false;
            SceneNode* nd = cl->addChild(k == 0 ? "cockpit.lamp.lights" : "cockpit.lamp.brake");
            nd->transform.position = {k == 0 ? -kDialX : kDialX, -0.037f, 0.0008f};
            nd->addMesh(panel(-0.0055f, -0.0055f, 0.0055f, 0.0055f).mesh(), m);
            nd->visible = false;
            (k == 0 ? m_lampLights : m_lampBrake) = nd;
            (k == 0 ? m_lampMatL : m_lampMatB) = m;
        }
    }

    size_t tris = 0;
    for (auto& [key, e] : stat) {
        m_root->addMesh(e.second.mesh(), e.first);
        tris += e.second.i.size() / 3;
    }
    if (textures) textures->flush();   // the models' own maps (seat) were requested after the villa's flush
    update(0.0f, CockpitInput{});
    LOG_INFO("cockpit: %zu static materials, %zu static triangles, font %s", stat.size(), tris, font.ok ? "ok" : "missing");
    return true;
}

// =====================================================================================
// Per frame
// =====================================================================================
void CarCockpit::update(float dt, const CockpitInput& in) {
    if (!m_root) return;
    if (in.ignition && !m_wasOn) m_sweep = 0.0f;   // key on: the needles sweep the dials once
    if (!in.ignition) m_sweep = -1.0f;
    m_wasOn = in.ignition;
    m_backlight += ((in.ignition ? 1.0f : 0.0f) - m_backlight) * (1.0f - std::exp(-dt * 5.0f));
    if (dt <= 0.0f) m_backlight = in.ignition ? 1.0f : 0.0f;

    float speedT = in.ignition ? std::clamp(std::abs(in.speedKmh) / kSpeedMax, 0.0f, 1.0f) : 0.0f;
    float tachT = in.ignition ? std::clamp(in.rpm / kRpmMax, 0.0f, 1.0f) : 0.0f;
    if (m_sweep >= 0.0f) {
        m_sweep += dt;
        float s = m_sweep / 1.6f, sw;
        if (s < 0.42f) sw = glm::smoothstep(0.0f, 0.42f, s);
        else if (s < 0.55f) sw = 1.0f;
        else sw = 1.0f - glm::smoothstep(0.55f, 1.0f, s);
        speedT = std::max(speedT, sw);
        tachT = std::max(tachT, sw);
        if (s >= 1.0f) m_sweep = -1.0f;
    }
    const float speedDeg = -kSweep + 2.0f * kSweep * speedT, tachDeg = -kSweep + 2.0f * kSweep * tachT;
    if (dt <= 0.0f) { m_speedDeg = speedDeg; m_tachDeg = tachDeg; }
    // needle inertia: the speedometer is damped more than the rev counter
    m_speedDeg += (speedDeg - m_speedDeg) * (1.0f - std::exp(-dt * 9.0f));
    m_tachDeg += (tachDeg - m_tachDeg) * (1.0f - std::exp(-dt * 16.0f));
    m_speedNeedle->transform.rotation = glm::angleAxis(glm::radians(-m_speedDeg), glm::vec3(0, 0, 1));
    m_tachNeedle->transform.rotation = glm::angleAxis(glm::radians(-m_tachDeg), glm::vec3(0, 0, 1));

    // the rim turns with the front wheels; clockwise seen by the driver = negative about +z
    m_rimDeg = in.steerDeg * kSteeringRatio;
    m_rim->transform.rotation = glm::angleAxis(glm::radians(-m_rimDeg), glm::vec3(0, 0, 1));

    // digital speed (no leading zeros) and the gear
    m_shownSpeed = std::clamp(static_cast<int>(std::lround(std::abs(in.speedKmh))), 0, 399);
    auto cell = [](char c) { const char* p = std::strchr(kGlyphs, c); return p ? static_cast<float>(p - kGlyphs) : 15.0f; };
    const int digits[3] = {m_shownSpeed / 100, m_shownSpeed / 10 % 10, m_shownSpeed % 10};
    for (int k = 0; k < 3; ++k) {
        bool show = in.ignition && (k == 2 || (k == 1 && m_shownSpeed >= 10) || (k == 0 && m_shownSpeed >= 100));
        m_digit[k]->visible = show;
        m_digitMat[k]->uvOffset = glm::vec2(cell(static_cast<char>('0' + digits[k])) / 16.0f, 0.0f);
    }
    m_gearChar = !in.ignition ? 'P' : in.gear < 0 ? 'R' : in.gear == 0 ? 'N' : static_cast<char>('0' + std::min(in.gear, 9));
    m_gearMat->uvOffset = glm::vec2(cell(m_gearChar) / 16.0f, 0.0f);
    m_gear->visible = m_backlight > 0.02f;

    // backlight: the printed face, the needles and the read-outs glow with the ignition
    const float bl = m_backlight;
    m_face->emissiveIntensity = 1.6f * bl;
    m_needle->emissiveIntensity = 0.3f + 5.0f * bl;
    for (auto& m : m_digitMat) m->emissiveIntensity = 2.6f * bl;
    m_gearMat->emissiveIntensity = 2.6f * bl;
    m_screen->emissiveIntensity = 1.3f * bl;
    m_ambientMat->emissiveIntensity = 0.6f * in.ambient * (0.12f + 0.88f * in.dark);
    m_domeMat->emissiveIntensity = 1.5f * in.dome;
    m_lampLights->visible = in.ignition && in.lights;
    m_lampBrake->visible = in.ignition && in.handBrake;
    m_lampMatL->emissiveIntensity = m_lampMatB->emissiveIntensity = 3.0f * bl;
}

} // namespace sv
