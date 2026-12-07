#pragma once
// Minimal UI overlay for core-profile OpenGL (FreeGLUT's bitmap fonts need the legacy
// fixed-function pipeline). Glyphs are baked once with stb_truetype from a Windows
// system font into an R8 atlas; text and translucent panels are batched into one
// dynamic vertex buffer and drawn with a single draw call per frame.
#include "render/Shader.h"

#include <glm/glm.hpp>
#include <string>
#include <vector>

namespace sv {

class TextOverlay {
public:
    ~TextOverlay();
    bool init(float pixelHeight);

    void begin(int viewportW, int viewportH);
    void rect(float x, float y, float w, float h, const glm::vec4& color);
    // returns the advance width in pixels
    float text(float x, float y, const std::string& s, const glm::vec4& color);
    float measure(const std::string& s) const;
    void end();   // uploads + draws (expects blending state set by the caller)

    float lineHeight() const { return m_lineHeight; }

private:
    struct V { glm::vec2 pos, uv; glm::vec4 color; };
    std::vector<V> m_verts;
    Shader m_shader;
    GLuint m_vao = 0, m_vbo = 0, m_atlas = 0;
    int m_atlasSize = 512;
    float m_lineHeight = 18.0f, m_ascent = 14.0f;
    int m_vw = 1, m_vh = 1;
    size_t m_capacity = 0;
    std::vector<unsigned char> m_charData;   // stbtt_bakedchar[96]
};

} // namespace sv
