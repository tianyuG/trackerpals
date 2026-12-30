// Reads ISF effects (Interactive Shader Format, https://isf.video): one text
// file with a JSON header in its first comment, followed by GLSL. This part
// knows nothing about OpenGL; visualizer.cpp runs what it returns.
#pragma once

#include <map>
#include <string>
#include <vector>

namespace tp {

struct IsfInput {
    std::string name, type;   // "audio", "audioFFT", "image", "float", "bool", ...
    float value[4] = {0, 0, 0, 0};  // DEFAULT
    int max = 0;              // audio and audioFFT: how many columns the effect wants; 0 = ours
};

struct IsfPass {
    std::string target;       // empty: draws to the screen
    bool persistent = false, is_float = false;
    std::string width, height;  // expressions such as "$WIDTH/2"; empty = full size
};

struct IsfEffect {
    std::string description, credit;
    std::vector<IsfInput> inputs;
    std::vector<IsfPass> passes;  // at least one
    std::string fragment, vertex;  // complete GLSL ES sources
};

// `vertex_src` is the optional .vs file; empty means the standard one. `es3`
// picks GLSL ES 3.00 over 1.00.
bool isf_parse(const std::string& src, const std::string& vertex_src, bool es3, IsfEffect& out, std::string& err);

// Evaluates a pass size: numbers, $NAME, + - * / %, brackets, and floor, ceil,
// round, sqrt, abs, min, max. Returns `fallback` for an empty or bad expression.
double isf_size(const std::string& expr, const std::map<std::string, double>& vars, double fallback);

}  // namespace tp
