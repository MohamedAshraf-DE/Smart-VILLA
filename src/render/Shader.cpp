#include "render/Shader.h"

#include "core/Log.h"
#include "core/Paths.h"

#include <sstream>

namespace sv {

Shader::~Shader() {
    if (m_program) glDeleteProgram(m_program);
}

bool Shader::preprocess(const std::string& file, std::string& out, SourceMap& map, int depth) {
    if (depth > 8) { LOG_ERROR("shader include depth exceeded at %s", file.c_str()); return false; }
    std::string text;
    if (!paths::readTextFile(paths::shader(file), text)) {
        LOG_ERROR("cannot read shader file %s", paths::shader(file).c_str());
        return false;
    }
    const int fileIndex = static_cast<int>(map.files.size());
    map.files.push_back(file);
    out += "#line 1 " + std::to_string(fileIndex) + "\n";

    std::istringstream in(text);
    std::string line;
    int lineNo = 0;
    while (std::getline(in, line)) {
        ++lineNo;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        size_t p = line.find("#include");
        if (p != std::string::npos && line.find_first_not_of(" \t") == p) {
            size_t a = line.find('"', p), b = line.find('"', a + 1);
            if (a == std::string::npos || b == std::string::npos) {
                LOG_ERROR("%s(%d): malformed #include", file.c_str(), lineNo);
                return false;
            }
            if (!preprocess(line.substr(a + 1, b - a - 1), out, map, depth + 1)) return false;
            out += "#line " + std::to_string(lineNo + 1) + " " + std::to_string(fileIndex) + "\n";
            continue;
        }
        out += line;
        out += '\n';
    }
    return true;
}

GLuint Shader::compile(GLenum stage, const std::string& file, std::string& errorLog) {
    SourceMap map;
    std::string body;
    if (!preprocess(file, body, map, 0)) { errorLog = "preprocess failed"; return 0; }

    std::string header = "#version 450 core\n";
    std::stringstream defs(m_defines);
    std::string d;
    while (std::getline(defs, d, ';'))
        if (!d.empty()) header += "#define " + d + "\n";
    std::string src = header + body;

    GLuint sh = glCreateShader(stage);
    const char* p = src.c_str();
    glShaderSource(sh, 1, &p, nullptr);
    glCompileShader(sh);
    GLint ok = 0;
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        GLint len = 0;
        glGetShaderiv(sh, GL_INFO_LOG_LENGTH, &len);
        std::string log(static_cast<size_t>(len > 1 ? len : 1), '\0');
        glGetShaderInfoLog(sh, len, nullptr, log.data());
        // Driver messages look like "2(57) : error ..." where 2 is the source-string number
        // set by our #line directives; print the mapping so the file can be found.
        errorLog = log + "\n  source string numbers:";
        for (size_t i = 0; i < map.files.size(); ++i)
            errorLog += "\n    " + std::to_string(i) + " = " + map.files[i];
        glDeleteShader(sh);
        return 0;
    }
    return sh;
}

bool Shader::load(const std::string& name, const std::string& vsFile, const std::string& fsFile,
                  const std::string& defines) {
    m_name = name; m_vs = vsFile; m_fs = fsFile; m_defines = defines;
    return reload();
}

bool Shader::loadCompute(const std::string& name, const std::string& csFile, const std::string& defines) {
    m_name = name; m_vs.clear(); m_fs = csFile; m_defines = defines;
    return reload();
}

bool Shader::reload() {
    std::string err;
    if (m_vs.empty()) {   // compute program
        GLuint cs = compile(GL_COMPUTE_SHADER, m_fs, err);
        if (!cs) { LOG_ERROR("compute shader '%s' (%s) failed:\n%s", m_name.c_str(), m_fs.c_str(), err.c_str()); return false; }
        GLuint prog = glCreateProgram();
        glAttachShader(prog, cs);
        glLinkProgram(prog);
        glDeleteShader(cs);
        GLint ok = 0;
        glGetProgramiv(prog, GL_LINK_STATUS, &ok);
        if (!ok) { LOG_ERROR("link of compute shader '%s' failed", m_name.c_str()); glDeleteProgram(prog); return false; }
        if (m_program) glDeleteProgram(m_program);
        m_program = prog;
        m_locations.clear();
        m_fastLocations.clear();
        return true;
    }
    GLuint vs = compile(GL_VERTEX_SHADER, m_vs, err);
    if (!vs) { LOG_ERROR("vertex shader '%s' (%s) failed:\n%s", m_name.c_str(), m_vs.c_str(), err.c_str()); return false; }
    GLuint fs = compile(GL_FRAGMENT_SHADER, m_fs, err);
    if (!fs) {
        glDeleteShader(vs);
        LOG_ERROR("fragment shader '%s' (%s) failed:\n%s", m_name.c_str(), m_fs.c_str(), err.c_str());
        return false;
    }
    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glLinkProgram(prog);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint ok = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        GLint len = 0;
        glGetProgramiv(prog, GL_INFO_LOG_LENGTH, &len);
        std::string log(static_cast<size_t>(len > 1 ? len : 1), '\0');
        glGetProgramInfoLog(prog, len, nullptr, log.data());
        LOG_ERROR("link of shader '%s' failed:\n%s", m_name.c_str(), log.c_str());
        glDeleteProgram(prog);
        return false;
    }
    if (m_program) glDeleteProgram(m_program);
    m_program = prog;
    m_locations.clear();
    m_fastLocations.clear();
    return true;
}

GLint Shader::loc(const char* uniform) {
    auto f = m_fastLocations.find(uniform);
    if (f != m_fastLocations.end()) return f->second;
    GLint fast = glGetUniformLocation(m_program, uniform);
    m_fastLocations.emplace(uniform, fast);
    return fast;
}

GLint Shader::locByName(const std::string& uniform) {
    auto it = m_locations.find(uniform);
    if (it != m_locations.end()) return it->second;
    GLint l = glGetUniformLocation(m_program, uniform.c_str());
    m_locations.emplace(uniform, l);
    return l;
}

} // namespace sv
