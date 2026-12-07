#include "core/Paths.h"

#include <filesystem>
#include <fstream>
#include <sstream>
#include <windows.h>

namespace fs = std::filesystem;

namespace sv::paths {

static std::string g_root;

static bool looksLikeRoot(const fs::path& p) {
    std::error_code ec;
    return fs::is_directory(p / "assets", ec) && fs::is_directory(p / "shaders", ec);
}

bool init() {
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    fs::path dir = fs::path(exe).parent_path();
    for (int i = 0; i < 6 && !dir.empty(); ++i) {
        if (looksLikeRoot(dir)) { g_root = dir.generic_string() + "/"; return true; }
        if (dir == dir.parent_path()) break;
        dir = dir.parent_path();
    }
    fs::path cwd = fs::current_path();
    if (looksLikeRoot(cwd)) { g_root = cwd.generic_string() + "/"; return true; }
    g_root = cwd.generic_string() + "/";
    return false;
}

const std::string& root() { return g_root; }
std::string asset(const std::string& rel) { return g_root + "assets/" + rel; }
std::string shader(const std::string& rel) { return g_root + "shaders/" + rel; }

std::string output(const std::string& dir) {
    std::string p = g_root + dir + "/";
    std::error_code ec;
    fs::create_directories(p, ec);
    return p;
}

bool readTextFile(const std::string& path, std::string& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::stringstream ss;
    ss << f.rdbuf();
    out = ss.str();
    return true;
}

} // namespace sv::paths
