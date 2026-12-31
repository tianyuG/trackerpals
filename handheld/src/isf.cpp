#include "isf.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <utility>

namespace tp {

namespace {

// ---- JSON --------------------------------------------------------------

struct Json {
    enum Type { Null, Bool, Number, String, Array, Object } type = Null;
    double num = 0;
    std::string str;
    std::vector<Json> items;
    std::vector<std::pair<std::string, Json>> fields;

    const Json* get(const char* name) const {
        for (auto& f : fields)
            if (f.first == name) return &f.second;
        return nullptr;
    }
    std::string text(const char* name) const {
        const Json* j = get(name);
        if (!j) return "";
        if (j->type == Number) return std::to_string(j->num);  // WIDTH may be a plain number
        return j->str;
    }
    bool flag(const char* name) const {
        const Json* j = get(name);
        return j && (j->num != 0 || j->str == "true" || j->str == "1");
    }
};

class JsonReader {
public:
    explicit JsonReader(const std::string& s) : s_(s) {}
    bool read(Json& out) { return value(out, 0); }
    size_t pos() const { return i_; }

private:
    void space() {
        while (i_ < s_.size() && isspace(static_cast<unsigned char>(s_[i_]))) ++i_;
    }
    bool take(char c) {
        space();
        if (i_ >= s_.size() || s_[i_] != c) return false;
        ++i_;
        return true;
    }
    bool word(const char* w) {
        size_t n = strlen(w);
        if (s_.compare(i_, n, w) != 0) return false;
        i_ += n;
        return true;
    }
    bool string(std::string& out) {
        if (!take('"')) return false;
        while (i_ < s_.size() && s_[i_] != '"') {
            char c = s_[i_++];
            if (c != '\\' || i_ >= s_.size()) {
                out += c;
                continue;
            }
            c = s_[i_++];
            if (c == 'n') out += '\n';
            else if (c == 't') out += '\t';
            else if (c == 'u') {
                i_ = std::min(s_.size(), i_ + 4);
                out += '?';
            } else if (c != 'r' && c != 'b' && c != 'f') out += c;
        }
        return take('"');
    }
    bool value(Json& out, int depth) {
        space();
        if (i_ >= s_.size() || depth > 32) return false;
        char c = s_[i_];
        if (c == '"') {
            out.type = Json::String;
            return string(out.str);
        }
        if (c == '{' || c == '[') {
            bool object = c == '{';
            char end = object ? '}' : ']';
            out.type = object ? Json::Object : Json::Array;
            ++i_;
            while (!take(end)) {
                Json v;
                std::string name;
                if (object && !(string(name) && take(':'))) return false;
                if (!value(v, depth + 1)) return false;
                if (object) out.fields.emplace_back(name, std::move(v));
                else out.items.push_back(std::move(v));
                if (!take(',')) return take(end);
            }
            return true;
        }
        if (word("true")) { out.type = Json::Bool; out.num = 1; return true; }
        if (word("false")) { out.type = Json::Bool; return true; }
        if (word("null")) return true;
        char* end = nullptr;
        out.num = strtod(s_.c_str() + i_, &end);
        if (end == s_.c_str() + i_) return false;
        out.type = Json::Number;
        i_ = static_cast<size_t>(end - s_.c_str());
        return true;
    }

    const std::string& s_;
    size_t i_ = 0;
};

// ---- GLSL --------------------------------------------------------------

bool ident(char c) { return isalnum(static_cast<unsigned char>(c)) || c == '_'; }

bool valid_name(const std::string& n) {
    return !n.empty() && !isdigit(static_cast<unsigned char>(n[0])) && std::all_of(n.begin(), n.end(), ident);
}

// Turns ISF's image calls into plain GLSL ES. Lines stay where they were, so
// the compiler's line numbers match the file.
std::string translate(const std::string& s, bool es3) {
    std::string out;
    size_t i = 0;
    while (i < s.size()) {
        if (s.compare(i, 2, "//") == 0) {
            size_t e = std::min(s.find('\n', i), s.size());
            i = e;
            continue;
        }
        if (s.compare(i, 2, "/*") == 0) {
            size_t e = s.find("*/", i + 2);
            e = e == std::string::npos ? s.size() : e + 2;
            out += ' ';
            out.append(static_cast<size_t>(std::count(s.begin() + static_cast<long>(i), s.begin() + static_cast<long>(e), '\n')), '\n');
            i = e;
            continue;
        }
        if (s.compare(i, 8, "#version") == 0) {
            i = std::min(s.find('\n', i), s.size());
            continue;
        }
        if (!ident(s[i])) {
            out += s[i++];
            continue;
        }
        size_t start = i;
        while (i < s.size() && ident(s[i])) ++i;
        std::string w = s.substr(start, i - start);
        if (w == "IMG_PIXEL" || w == "IMG_SIZE") {
            size_t p = i;
            while (p < s.size() && isspace(static_cast<unsigned char>(s[p]))) ++p;
            size_t a = p < s.size() && s[p] == '(' ? p + 1 : std::string::npos;
            while (a < s.size() && isspace(static_cast<unsigned char>(s[a]))) ++a;
            size_t b = a;
            while (b < s.size() && ident(s[b])) ++b;
            if (a != std::string::npos && b > a) {
                std::string name = s.substr(a, b - a);
                if (w == "IMG_SIZE") {
                    out += "(tpsize_" + name;
                } else {
                    out += "tp_pixel(" + name + ", tpsize_" + name;
                }
                i = b;
                continue;
            }
        }
        if (es3 && w == "gl_FragColor") w = "tp_FragColor";
        out += w;
    }
    return out;
}

// ---- size expressions --------------------------------------------------

class SizeReader {
public:
    SizeReader(const std::string& s, const std::map<std::string, double>& vars) : s_(s), vars_(vars) {}
    bool read(double& out) {
        out = sum(0);
        space();
        return ok_ && i_ == s_.size() && std::isfinite(out);
    }

private:
    void space() {
        while (i_ < s_.size() && isspace(static_cast<unsigned char>(s_[i_]))) ++i_;
    }
    bool take(char c) {
        space();
        if (i_ >= s_.size() || s_[i_] != c) return false;
        ++i_;
        return true;
    }
    double sum(int depth) {
        double v = product(depth);
        for (;;) {
            if (take('+')) v += product(depth);
            else if (take('-')) v -= product(depth);
            else return v;
        }
    }
    double product(int depth) {
        double v = atom(depth);
        for (;;) {
            if (take('*')) v *= atom(depth);
            else if (take('/')) v /= atom(depth);
            else if (take('%')) v = std::fmod(v, atom(depth));
            else return v;
        }
    }
    double atom(int depth) {
        if (depth > 32) return fail();
        if (take('-')) return -atom(depth + 1);
        if (take('(')) {
            double v = sum(depth + 1);
            return take(')') ? v : fail();
        }
        space();
        if (i_ >= s_.size()) return fail();
        if (s_[i_] == '$') {
            ++i_;
            auto it = vars_.find(name());
            return it == vars_.end() ? fail() : it->second;
        }
        if (isalpha(static_cast<unsigned char>(s_[i_]))) {
            std::string f = name();
            if (!take('(')) return fail();
            double a = sum(depth + 1), b = 0;
            bool two = take(',');
            if (two) b = sum(depth + 1);
            if (!take(')')) return fail();
            if (two) return f == "min" ? std::min(a, b) : f == "max" ? std::max(a, b) : fail();
            return f == "floor" ? std::floor(a) : f == "ceil" ? std::ceil(a) : f == "round" ? std::round(a)
                 : f == "sqrt" ? std::sqrt(a) : f == "abs" ? std::fabs(a) : fail();
        }
        char* end = nullptr;
        double v = strtod(s_.c_str() + i_, &end);
        if (end == s_.c_str() + i_) return fail();
        i_ = static_cast<size_t>(end - s_.c_str());
        return v;
    }
    std::string name() {
        size_t a = i_;
        while (i_ < s_.size() && ident(s_[i_])) ++i_;
        return s_.substr(a, i_ - a);
    }
    double fail() {
        ok_ = false;
        return 0;
    }

    const std::string& s_;
    const std::map<std::string, double>& vars_;
    size_t i_ = 0;
    bool ok_ = true;
};

}  // namespace

double isf_size(const std::string& expr, const std::map<std::string, double>& vars, double fallback) {
    if (expr.empty()) return fallback;
    double v = 0;
    return SizeReader(expr, vars).read(v) ? v : fallback;
}

bool isf_parse(const std::string& src, const std::string& vertex_src, bool es3, IsfEffect& out, std::string& err) {
    out = IsfEffect();
    size_t open = src.find("/*"), close = src.find("*/", open == std::string::npos ? 0 : open);
    size_t brace = src.find('{', open == std::string::npos ? 0 : open);
    if (open == std::string::npos || close == std::string::npos || brace > close) {
        err = "Not an ISF effect: the file must start with a /*{ ... }*/ header";
        return false;
    }
    std::string header = src.substr(brace, close - brace);
    Json root;
    JsonReader reader(header);
    if (!reader.read(root) || root.type != Json::Object) {
        size_t at = std::min(src.size(), brace + reader.pos());
        err = "The JSON header has a mistake near line " +
              std::to_string(1 + std::count(src.begin(), src.begin() + static_cast<long>(at), '\n'));
        return false;
    }
    out.description = root.text("DESCRIPTION");
    out.credit = root.text("CREDIT");
    if (const Json* imported = root.get("IMPORTED")) {
        if (!imported->fields.empty() || !imported->items.empty()) {
            err = "This effect loads picture files (IMPORTED), which TrackerPals can't do";
            return false;
        }
    }

    std::string uniforms;
    auto sampler = [&](const std::string& n) {
        uniforms += "uniform sampler2D " + n + ";\nuniform vec2 tpsize_" + n + ";\n";
    };
    if (const Json* inputs = root.get("INPUTS")) {
        for (auto& j : inputs->items) {
            IsfInput in;
            in.name = j.text("NAME");
            in.type = j.text("TYPE");
            if (!valid_name(in.name)) {
                err = "An input has a missing or invalid NAME: \"" + in.name + "\"";
                return false;
            }
            if (const Json* m = j.get("MAX")) in.max = static_cast<int>(m->num);
            if (const Json* d = j.get("DEFAULT")) {
                in.value[0] = static_cast<float>(d->num);
                for (size_t k = 0; k < d->items.size() && k < 4; ++k) in.value[k] = static_cast<float>(d->items[k].num);
            }
            if (in.type == "image" && in.name != "channels" && in.name != "message") {
                err = "This effect changes a picture or video (input \"" + in.name + "\"), and there isn't one here";
                return false;
            }
            if (in.type == "audio" || in.type == "audioFFT" || in.type == "image") sampler(in.name);
            else if (in.type == "float") uniforms += "uniform float " + in.name + ";\n";
            else if (in.type == "long") uniforms += "uniform int " + in.name + ";\n";
            else if (in.type == "bool" || in.type == "event") uniforms += "uniform bool " + in.name + ";\n";
            else if (in.type == "point2D") uniforms += "uniform vec2 " + in.name + ";\n";
            else if (in.type == "color") uniforms += "uniform vec4 " + in.name + ";\n";
            else {
                err = "Input \"" + in.name + "\" has an unknown TYPE: \"" + in.type + "\"";
                return false;
            }
            out.inputs.push_back(in);
        }
    }
    if (const Json* passes = root.get("PASSES")) {
        for (auto& j : passes->items) {
            IsfPass p;
            p.target = j.text("TARGET");
            p.persistent = j.flag("PERSISTENT");
            p.is_float = j.flag("FLOAT");
            p.width = j.text("WIDTH");
            p.height = j.text("HEIGHT");
            if (!p.target.empty()) {
                if (!valid_name(p.target)) {
                    err = "A pass has an invalid TARGET: \"" + p.target + "\"";
                    return false;
                }
                bool seen = false;
                for (auto& q : out.passes) seen = seen || q.target == p.target;
                if (!seen) sampler(p.target);
            }
            out.passes.push_back(p);
        }
    }
    if (out.passes.empty()) out.passes.emplace_back();

    std::string common = es3 ? "#version 300 es\n" : "#version 100\n";
    common += "precision highp float;\nprecision highp int;\nprecision highp sampler2D;\n";
    std::string shared =
        "uniform int PASSINDEX;\nuniform int FRAMEINDEX;\nuniform vec2 RENDERSIZE;\n"
        "uniform float TIME;\nuniform float TIMEDELTA;\nuniform vec4 DATE;\n" + uniforms +
        "#define vv_FragNormCoord isf_FragNormCoord\n"
        "#define IMG_NORM_PIXEL(i, c) texture2D(i, c)\n"
        "#define IMG_THIS_PIXEL(i) texture2D(i, isf_FragNormCoord)\n"
        "#define IMG_THIS_NORM_PIXEL(i) texture2D(i, isf_FragNormCoord)\n"
        "vec4 tp_pixel(sampler2D s, vec2 size, vec2 c) { return texture2D(s, c / size); }\n";
    // In GLSL ES 1.00 "#line N" numbers the line after the next one.
    const char* first_line = es3 ? "#line 1\n" : "#line 0\n";

    out.fragment = common +
        (es3 ? "#define varying in\n#define texture2D texture\nout vec4 tp_FragColor;\n" : "") +
        "varying vec2 isf_FragNormCoord;\n" + shared + first_line + translate(src, es3);
    out.vertex = common +
        (es3 ? "#define varying out\n#define attribute in\n#define texture2D texture\n" : "") +
        "attribute vec2 tp_position;\nvarying vec2 isf_FragNormCoord;\n" + shared +
        "void isf_vertShaderInit() {\n  gl_Position = vec4(tp_position, 0.0, 1.0);\n"
        "  isf_FragNormCoord = tp_position * 0.5 + 0.5;\n}\n" + first_line +
        (vertex_src.empty() ? "void main() { isf_vertShaderInit(); }\n" : translate(vertex_src, es3));
    return true;
}

}  // namespace tp
