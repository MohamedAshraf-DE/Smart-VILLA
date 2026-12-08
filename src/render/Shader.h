#pragma once
// GLSL program wrapper.
//  * prepends "#version 450 core" and optional #defines (one source file -> several variants)
//  * resolves  #include "file.glsl"  relative to the shaders folder
//  * logs compile/link errors with the original file name and line
//  * caches uniform locations
#include "render/GL.h"

#include <glm/glm.hpp>
#include <string>
#include <unordered_map>
#include <vector>

namespace sv {

class Shader {
public:
    Shader() = default;
    ~Shader();
    Shader(const Shader&) = delete;
    Shader& operator=(const Shader&) = delete;

    // vs/fs are file names relative to shaders/, defines like "SHADOW_PASS;ALPHA_TEST".
    bool load(const std::string& name, const std::string& vsFile, const std::string& fsFile,
              const std::string& defines = "");
    bool loadCompute(const std::string& name, const std::string& csFile, const std::string& defines = "");
    bool reload();          // hot reload (F5); keeps the old program if compilation fails
    void use() const { glUseProgram(m_program); }
    GLuint id() const { return m_program; }
    const std::string& name() const { return m_name; }

    GLint loc(const char* uniform);              // pass string literals (cached by address)
    GLint locByName(const std::string& uniform);  // for computed names
    void set(const char* u, int v)              { glUniform1i(loc(u), v); }
    void set(const char* u, float v)            { glUniform1f(loc(u), v); }
    void set(const char* u, const glm::vec2& v) { glUniform2fv(loc(u), 1, &v[0]); }
    void set(const char* u, const glm::vec3& v) { glUniform3fv(loc(u), 1, &v[0]); }
    void set(const char* u, const glm::vec4& v) { glUniform4fv(loc(u), 1, &v[0]); }
    void set(const char* u, const glm::ivec4& v){ glUniform4iv(loc(u), 1, &v[0]); }
    void set(const char* u, const glm::mat3& v) { glUniformMatrix3fv(loc(u), 1, GL_FALSE, &v[0][0]); }
    void set(const char* u, const glm::mat4& v) { glUniformMatrix4fv(loc(u), 1, GL_FALSE, &v[0][0]); }

private:
    struct SourceMap { std::vector<std::string> files; };
    bool   preprocess(const std::string& file, std::string& out, SourceMap& map, int depth);
    GLuint compile(GLenum stage, const std::string& file, std::string& errorLog);

    GLuint m_program = 0;
    std::string m_name, m_vs, m_fs, m_defines;
    std::unordered_map<std::string, GLint> m_locations;
    std::unordered_map<const void*, GLint> m_fastLocations;   // keyed by string-literal address
};

} // namespace sv
