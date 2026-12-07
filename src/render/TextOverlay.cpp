#include "render/TextOverlay.h"

#include "core/Log.h"
#include "core/Paths.h"

#include <cstddef>
#include <stb_truetype.h>

namespace sv {

TextOverlay::~TextOverlay() {
    if (m_vbo) glDeleteBuffers(1, &m_vbo);
    if (m_vao) glDeleteVertexArrays(1, &m_vao);
    if (m_atlas) glDeleteTextures(1, &m_atlas);
}

bool TextOverlay::init(float pixelHeight) {
    if (!m_shader.load("text", "text.vert", "text.frag")) return false;

    // The font is read from the Windows installation at runtime (not redistributed).
    std::string font;
    const char* candidates[] = {"C:/Windows/Fonts/segoeui.ttf", "C:/Windows/Fonts/arial.ttf", "C:/Windows/Fonts/tahoma.ttf"};
    for (const char* c : candidates)
        if (paths::readTextFile(c, font)) break;
    if (font.empty()) { LOG_ERROR("no system font found for the overlay"); return false; }

    std::vector<unsigned char> bitmap(static_cast<size_t>(m_atlasSize) * m_atlasSize, 0);
    m_charData.resize(sizeof(stbtt_bakedchar) * 96);
    auto* cd = reinterpret_cast<stbtt_bakedchar*>(m_charData.data());
    // leave the first 4x4 texels free and white: used to draw solid panels with the same shader
    int res = stbtt_BakeFontBitmap(reinterpret_cast<const unsigned char*>(font.data()), 0, pixelHeight,
                                   bitmap.data() + 4 * m_atlasSize, m_atlasSize, m_atlasSize - 4, 32, 96, cd);
    if (res == 0) LOG_WARN("font atlas too small");
    for (int i = 0; i < 96; ++i) { cd[i].y0 += 4; cd[i].y1 += 4; }
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x) bitmap[y * m_atlasSize + x] = 255;

    stbtt_fontinfo info;
    stbtt_InitFont(&info, reinterpret_cast<const unsigned char*>(font.data()), 0);
    int ascent, descent, gap;
    stbtt_GetFontVMetrics(&info, &ascent, &descent, &gap);
    float scale = stbtt_ScaleForPixelHeight(&info, pixelHeight);
    m_ascent = ascent * scale;
    m_lineHeight = (ascent - descent + gap) * scale;

    glCreateTextures(GL_TEXTURE_2D, 1, &m_atlas);
    glTextureStorage2D(m_atlas, 1, GL_R8, m_atlasSize, m_atlasSize);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTextureSubImage2D(m_atlas, 0, 0, 0, m_atlasSize, m_atlasSize, GL_RED, GL_UNSIGNED_BYTE, bitmap.data());
    glTextureParameteri(m_atlas, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTextureParameteri(m_atlas, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

    glCreateVertexArrays(1, &m_vao);
    glCreateBuffers(1, &m_vbo);
    glVertexArrayVertexBuffer(m_vao, 0, m_vbo, 0, sizeof(V));
    glEnableVertexArrayAttrib(m_vao, 0);
    glEnableVertexArrayAttrib(m_vao, 1);
    glEnableVertexArrayAttrib(m_vao, 2);
    glVertexArrayAttribFormat(m_vao, 0, 2, GL_FLOAT, GL_FALSE, offsetof(V, pos));
    glVertexArrayAttribFormat(m_vao, 1, 2, GL_FLOAT, GL_FALSE, offsetof(V, uv));
    glVertexArrayAttribFormat(m_vao, 2, 4, GL_FLOAT, GL_FALSE, offsetof(V, color));
    glVertexArrayAttribBinding(m_vao, 0, 0);
    glVertexArrayAttribBinding(m_vao, 1, 0);
    glVertexArrayAttribBinding(m_vao, 2, 0);
    return true;
}

void TextOverlay::begin(int w, int h) {
    m_vw = w; m_vh = h;
    m_verts.clear();
}

void TextOverlay::rect(float x, float y, float w, float h, const glm::vec4& c) {
    glm::vec2 uv(1.5f / m_atlasSize);
    V a{{x, y}, uv, c}, b{{x + w, y}, uv, c}, d{{x + w, y + h}, uv, c}, e{{x, y + h}, uv, c};
    m_verts.insert(m_verts.end(), {a, b, d, a, d, e});
}

float TextOverlay::measure(const std::string& s) const {
    const auto* cd = reinterpret_cast<const stbtt_bakedchar*>(m_charData.data());
    float w = 0;
    for (unsigned char ch : s)
        if (ch >= 32 && ch < 128) w += cd[ch - 32].xadvance;
    return w;
}

float TextOverlay::text(float x, float y, const std::string& s, const glm::vec4& color) {
    const auto* cd = reinterpret_cast<const stbtt_bakedchar*>(m_charData.data());
    float cx = x, cy = y + m_ascent;
    for (unsigned char ch : s) {
        if (ch < 32 || ch >= 128) continue;
        stbtt_aligned_quad q;
        stbtt_GetBakedQuad(cd, m_atlasSize, m_atlasSize, ch - 32, &cx, &cy, &q, 1);
        V a{{q.x0, q.y0}, {q.s0, q.t0}, color}, b{{q.x1, q.y0}, {q.s1, q.t0}, color};
        V c{{q.x1, q.y1}, {q.s1, q.t1}, color}, d{{q.x0, q.y1}, {q.s0, q.t1}, color};
        m_verts.insert(m_verts.end(), {a, b, c, a, c, d});
    }
    return cx - x;
}

void TextOverlay::end() {
    if (m_verts.empty()) return;
    size_t bytes = m_verts.size() * sizeof(V);
    if (bytes > m_capacity) {
        m_capacity = bytes * 2;
        glNamedBufferData(m_vbo, m_capacity, nullptr, GL_DYNAMIC_DRAW);
    }
    glNamedBufferSubData(m_vbo, 0, bytes, m_verts.data());
    m_shader.use();
    m_shader.set("uViewport", glm::vec2(static_cast<float>(m_vw), static_cast<float>(m_vh)));
    glBindTextureUnit(0, m_atlas);
    glBindVertexArray(m_vao);
    glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(m_verts.size()));
}

} // namespace sv
