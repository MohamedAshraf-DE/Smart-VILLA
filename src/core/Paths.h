#pragma once
// Locates the project root (the folder that contains "assets" and "shaders") by
// walking up from the executable, so the program runs from Visual Studio, from
// bin\Release or from a double-click without configuring a working directory.
#include <string>

namespace sv::paths {

bool               init();                       // returns false if the root was not found
const std::string& root();                       // with trailing '/'
std::string        asset(const std::string& rel);   // root + "assets/" + rel
std::string        shader(const std::string& rel);  // root + "shaders/" + rel
std::string        output(const std::string& dir);  // root + dir + '/', created if missing
bool               readTextFile(const std::string& path, std::string& out);

} // namespace sv::paths
