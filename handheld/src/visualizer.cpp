// The full-screen visualizer: runs ISF effects (see isf.h) with OpenGL ES,
// fed with the sound that is playing.
//
// It has its own GL context on the app's window, next to the one SDL's renderer
// uses for the rest of the UI. SDL switches back to its own when it draws again.
#define SDL_USE_BUILTIN_OPENGL_DEFINITIONS
#include <SDL2/SDL.h>
#include <SDL2/SDL_opengles2.h>

#include <dirent.h>
#include <sys/stat.h>
#include <time.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <complex>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <random>
#include <sstream>
#include <thread>

#include "engines.h"
#include "isf.h"
#include "m3u.h"
#include "screens.h"
#include "vfs.h"

namespace tp {

namespace {

const int kFftSize = 2048;
const int kWaveColumns = 512, kSpectrumColumns = 512;
const int kScales[] = {25, 50, 75, 100};
const double kBarSeconds = 4;
const GLenum kRgba16f = 0x881A;

// ---- OpenGL ES ---------------------------------------------------------

#define TP_GL_FUNCTIONS(X) \
    X(ActiveTexture) X(AttachShader) X(BindAttribLocation) X(BindBuffer) X(BindFramebuffer) X(BindTexture) \
    X(BlendColor) X(BlendFunc) X(BufferData) X(CheckFramebufferStatus) X(Clear) X(ClearColor) X(CompileShader) \
    X(CreateProgram) X(CreateShader) X(DeleteFramebuffers) X(DeleteProgram) X(DeleteShader) X(DeleteTextures) \
    X(Disable) X(DrawArrays) X(Enable) X(EnableVertexAttribArray) X(FramebufferTexture2D) X(GenBuffers) \
    X(GenFramebuffers) X(GenTextures) X(GetProgramInfoLog) X(GetProgramiv) X(GetShaderInfoLog) X(GetShaderiv) \
    X(GetString) X(GetUniformLocation) X(LinkProgram) X(PixelStorei) X(ReadPixels) X(ShaderSource) X(TexImage2D) \
    X(TexParameteri) X(TexSubImage2D) X(Uniform1f) X(Uniform1i) X(Uniform2f) X(Uniform4f) X(UseProgram) \
    X(VertexAttribPointer) X(Viewport)

struct Gl {
#define X(n) decltype(&::gl##n) n = nullptr;
    TP_GL_FUNCTIONS(X)
#undef X
    bool load() {
        bool ok = true;
#define X(n) n = reinterpret_cast<decltype(n)>(SDL_GL_GetProcAddress("gl" #n)); ok = ok && n;
        TP_GL_FUNCTIONS(X)
#undef X
        return ok;
    }
};

struct Buffer {
    GLuint texture = 0, fbo = 0;
    int w = 0, h = 0;
};

// ---- spectrum ----------------------------------------------------------

class Spectrum {
public:
    Spectrum() : window_(kFftSize), twiddle_(kFftSize / 2) {
        const double pi = std::acos(-1.0);
        for (int i = 0; i < kFftSize; ++i) window_[idx(i)] = static_cast<float>(0.5 - 0.5 * std::cos(2 * pi * i / kFftSize));
        for (int i = 0; i < kFftSize / 2; ++i)
            twiddle_[idx(i)] = std::polar(1.0f, static_cast<float>(-2 * pi * i / kFftSize));
    }

    // Loudness per pitch, 0..1 over 66 dB, with kSpectrumColumns columns from
    // 0 Hz to half the sample rate. Rises at once and falls smoothly.
    void update(const std::vector<float>& samples, double dt, std::vector<float>& bins) {
        bins.resize(kSpectrumColumns, 0.0f);
        std::vector<std::complex<float>>& a = work_;
        a.resize(kFftSize);
        for (int i = 0, j = 0; i < kFftSize; ++i) {
            a[idx(j)] = samples[idx(i)] * window_[idx(i)];
            int bit = kFftSize >> 1;
            for (; j & bit; bit >>= 1) j ^= bit;
            j |= bit;
        }
        for (int len = 2; len <= kFftSize; len <<= 1) {
            int half = len / 2, step = kFftSize / len;
            for (int i = 0; i < kFftSize; i += len)
                for (int k = 0; k < half; ++k) {
                    std::complex<float> w = twiddle_[idx(k * step)], b = a[idx(i + k + half)];
                    std::complex<float> v(b.real() * w.real() - b.imag() * w.imag(), b.real() * w.imag() + b.imag() * w.real());
                    a[idx(i + k + half)] = a[idx(i + k)] - v;
                    a[idx(i + k)] += v;
                }
        }
        const int group = kFftSize / 2 / kSpectrumColumns;
        float fall = static_cast<float>(dt * 1.8);
        for (int c = 0; c < kSpectrumColumns; ++c) {
            float peak = 0;
            for (int k = 0; k < group; ++k) peak = std::max(peak, std::norm(a[idx(c * group + k)]));
            float db = 10.0f * std::log10(peak + 1e-12f) - 20.0f * std::log10(kFftSize / 4.0f);
            // Music gets quieter towards the treble: lift it so all of it shows.
            db += 4.0f * std::log2(1.0f + c / 16.0f);
            float v = std::max(0.0f, std::min(1.0f, (db + 66.0f) / 66.0f));
            bins[idx(c)] = std::max(v, bins[idx(c)] - fall);
        }
    }

private:
    static size_t idx(int i) { return static_cast<size_t>(i); }
    std::vector<float> window_;
    std::vector<std::complex<float>> twiddle_, work_;
};

// ---- running an effect -------------------------------------------------

class EffectRunner {
public:
    ~EffectRunner() { shutdown(); }

    bool init(SDL_Window* window, std::string& err) {
        window_ = window;
        int major, minor, profile;
        SDL_GL_GetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, &profile);
        SDL_GL_GetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, &major);
        SDL_GL_GetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, &minor);
        old_context_ = SDL_GL_GetCurrentContext();
        old_interval_ = SDL_GL_GetSwapInterval();
        SDL_GL_SetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT, 0);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
        for (int version : {3, 2}) {
            SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, version);
            SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
            if (getenv("TP_GLES2") && version == 3) continue;  // for tests
            context_ = SDL_GL_CreateContext(window);
            if (context_) break;
            err = SDL_GetError();
            fprintf(stderr, "visualizer: no OpenGL ES %d: %s\n", version, err.c_str());
        }
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, profile);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, major);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, minor);
        if (!context_) {
            shutdown();
            return false;
        }
        if (SDL_GL_MakeCurrent(window_, context_) != 0 || !gl.load()) {
            err = std::string("OpenGL ES is incomplete: ") + SDL_GetError();
            shutdown();
            return false;
        }
        const char* version = reinterpret_cast<const char*>(gl.GetString(GL_VERSION));
        const char* renderer = reinterpret_cast<const char*>(gl.GetString(GL_RENDERER));
        const char* extensions = reinterpret_cast<const char*>(gl.GetString(GL_EXTENSIONS));
        std::string v = version ? version : "";
        es3_ = v.find("OpenGL ES 3") != std::string::npos && !getenv("TP_GLES2");
        std::string ext = extensions ? extensions : "";
        float_buffers_ = es3_ && (ext.find("EXT_color_buffer_half_float") != std::string::npos ||
                                  ext.find("EXT_color_buffer_float") != std::string::npos);
        vsync_ = SDL_GL_SetSwapInterval(1) == 0;
        fprintf(stderr, "visualizer: %s, %s, float buffers %s, vsync %s\n", v.c_str(), renderer ? renderer : "?",
                float_buffers_ ? "yes" : "no", vsync_ ? "yes" : "no");

        const float corners[] = {-1, -1, 1, -1, -1, 1, 1, 1};
        gl.GenBuffers(1, &quad_);
        gl.BindBuffer(GL_ARRAY_BUFFER, quad_);
        gl.BufferData(GL_ARRAY_BUFFER, sizeof corners, corners, GL_STATIC_DRAW);
        gl.EnableVertexAttribArray(0);
        gl.VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
        gl.PixelStorei(GL_UNPACK_ALIGNMENT, 1);

        const std::string vs =
            "attribute vec2 tp_position;\nuniform vec4 area;\nvarying vec2 at;\n"
            "void main() { at = tp_position * 0.5 + 0.5; gl_Position = vec4(tp_position * area.xy + area.zw, 0.0, 1.0); }\n";
        const std::string head = "precision mediump float;\nvarying highp vec2 at;\nuniform sampler2D image;\n";
        copy_ = program(vs, head + "void main() { gl_FragColor = vec4(texture2D(image, at).rgb, 1.0); }\n", err);
        if (copy_)  // SDL's surface is B, G, R, unused, with the top row first
            text_ = program(vs, head + "void main() { gl_FragColor = vec4(texture2D(image, vec2(at.x, 1.0 - at.y)).bgr, 1.0); }\n", err);
        if (!text_) {
            shutdown();
            return false;
        }
        text_tex_ = texture();
        return true;
    }

    bool ready() const { return context_ != nullptr; }
    bool vsync() const { return vsync_; }

    void begin() {
        if (SDL_GL_GetCurrentContext() != context_) SDL_GL_MakeCurrent(window_, context_);
    }

    bool load(const std::string& source, const std::string& vertex, std::string& err) {
        unload();
        if (!isf_parse(source, vertex, es3_, effect_, err)) return false;
        program_ = program(effect_.vertex, effect_.fragment, err);
        if (!program_) return false;
        for (auto& in : effect_.inputs)
            if (in.type == "audio" || in.type == "audioFFT" || in.type == "image") inputs_[in.name] = texture();
        frame_ = 0;
        return true;
    }

    // Whether the effect draws the tune's text.
    bool wants_message() const {
        for (auto& in : effect_.inputs)
            if (in.type == "image" && in.name == "message") return program_ != 0;
        return false;
    }

    // `strip` is from Gfx::text_strip().
    void set_message(const Gfx::TextStrip& strip) {
        auto it = inputs_.find("message");
        if (it == inputs_.end()) return;
        gl.ActiveTexture(GL_TEXTURE0);
        gl.BindTexture(GL_TEXTURE_2D, it->second);
        gl.TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, strip.width, strip.rows * Gfx::kTextStripH, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                      strip.pixels.data());
        sizes_["message"] = {strip.width, strip.rows * Gfx::kTextStripH};
        for (auto& in : effect_.inputs)
            if (in.name == "message_colored") in.value[0] = strip.colored;
    }

    // Draws one frame into the back buffer. The effect renders at `scale` percent.
    void draw(const AudioView& audio, const std::vector<float>& left, const std::vector<float>& right, double t, double dt,
              int scale) {
        int sw, sh;
        SDL_GL_GetDrawableSize(window_, &sw, &sh);
        gl.Disable(GL_BLEND);
        if (!program_) {
            clear(sw, sh);
            return;
        }
        int w = std::max(16, sw * scale / 100), h = std::max(16, sh * scale / 100);
        out_w = w;
        out_h = h;
        upload_audio(audio, left, right);

        std::map<std::string, double> vars = {{"WIDTH", w}, {"HEIGHT", h}};
        for (auto& in : effect_.inputs) vars[in.name] = in.value[0];
        Buffer* last = nullptr;
        for (size_t i = 0; i < effect_.passes.size(); ++i) {
            const IsfPass& p = effect_.passes[i];
            int pw = clamp_size(isf_size(p.width, vars, w)), ph = clamp_size(isf_size(p.height, vars, h));
            bool to_screen = p.target.empty() && scale == 100 && i + 1 == effect_.passes.size() && p.width.empty() && p.height.empty();
            if (to_screen) {
                gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
                pw = sw, ph = sh;
                last = nullptr;
            } else {
                // Draw into the spare and swap, because a pass may read its own last picture.
                resize(spares_[p.target], pw, ph, p.is_float);
                last = &spares_[p.target];
                gl.BindFramebuffer(GL_FRAMEBUFFER, last->fbo);
                if (!p.persistent) {  // nothing to keep: spare the GPU from loading it
                    gl.ClearColor(0, 0, 0, 1);
                    gl.Clear(GL_COLOR_BUFFER_BIT);
                }
            }
            gl.Viewport(0, 0, pw, ph);
            gl.UseProgram(program_);
            set_uniforms(static_cast<int>(i), pw, ph, t, dt);
            gl.DrawArrays(GL_TRIANGLE_STRIP, 0, 4);
            if (!to_screen) {
                std::swap(spares_[p.target], targets_[p.target]);
                last = &targets_[p.target];
            }
        }
        if (last) {
            gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
            gl.Viewport(0, 0, sw, sh);
            quad(copy_, last->texture, 1, 1, 0, 0);
        }
        ++frame_;
    }

    // Lays rows y..y+h of the UI surface over the picture. Black lets the
    // picture through, dimmed to `keep`.
    void overlay(SDL_Surface* s, int y, int h, float keep, bool changed) {
        int sw, sh;
        SDL_GL_GetDrawableSize(window_, &sw, &sh);
        h = std::min(h, s->h - y);
        gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
        gl.Viewport((sw - s->w) / 2, (sh - s->h) / 2, s->w, s->h);
        gl.ActiveTexture(GL_TEXTURE0);
        gl.BindTexture(GL_TEXTURE_2D, text_tex_);
        if (text_w_ != s->w || text_h_ != s->h) {
            gl.TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, s->w, s->h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
            text_w_ = s->w;
            text_h_ = s->h;
            changed = true;
        }
        if (changed)  // the surface has no padding at 4 bytes a pixel
            gl.TexSubImage2D(GL_TEXTURE_2D, 0, 0, y, s->w, h, GL_RGBA, GL_UNSIGNED_BYTE,
                             static_cast<Uint8*>(s->pixels) + y * s->pitch);
        gl.Enable(GL_BLEND);
        gl.BlendColor(keep, keep, keep, 1);
        gl.BlendFunc(GL_ONE, GL_CONSTANT_COLOR);
        // Draw the whole layout, cut down to the rows asked for.
        gl.Enable(GL_SCISSOR_TEST);
        scissor(sw, sh, s, y, h);
        quad(text_, text_tex_, 1, 1, 0, 0);
        gl.Disable(GL_SCISSOR_TEST);
        gl.Disable(GL_BLEND);
    }

    void swap() { SDL_GL_SwapWindow(window_); }

    // Video capture: hands the finished picture over, when one is wanted.
    void capture(Recorder& r) {
        if (!r.wants_frame()) return;
        int w, h;
        SDL_GL_GetDrawableSize(window_, &w, &h);
        capture_.resize(static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
        gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
        gl.ReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, capture_.data());
        r.frame_rgba_bottom_up(capture_.data(), w, h);
    }

    bool save(const std::string& bmp) {
        int w, h;
        SDL_GL_GetDrawableSize(window_, &w, &h);
        std::vector<Uint8> px(static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
        gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
        gl.ReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
        SDL_Surface* s = SDL_CreateRGBSurfaceWithFormat(0, w, h, 24, SDL_PIXELFORMAT_RGB24);
        if (!s) return false;
        for (int y = 0; y < h; ++y) {
            Uint8* to = static_cast<Uint8*>(s->pixels) + y * s->pitch;
            const Uint8* from = &px[static_cast<size_t>(h - 1 - y) * static_cast<size_t>(w) * 4];
            for (int x = 0; x < w; ++x) std::memcpy(to + x * 3, from + x * 4, 3);
        }
        bool ok = SDL_SaveBMP(s, bmp.c_str()) == 0;
        SDL_FreeSurface(s);
        return ok;
    }

    int out_w = 0, out_h = 0;

private:
    static int clamp_size(double v) { return static_cast<int>(std::max(1.0, std::min(2048.0, std::floor(v)))); }

    void scissor(int sw, int sh, SDL_Surface* s, int y, int h) {
        if (!scissor_) scissor_ = reinterpret_cast<decltype(scissor_)>(SDL_GL_GetProcAddress("glScissor"));
        if (scissor_) scissor_((sw - s->w) / 2, (sh - s->h) / 2 + s->h - y - h, s->w, h);
    }

    void clear(int w, int h) {
        gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
        gl.Viewport(0, 0, w, h);
        gl.ClearColor(0, 0, 0, 1);
        gl.Clear(GL_COLOR_BUFFER_BIT);
    }

    GLuint texture() {
        GLuint t = 0;
        gl.GenTextures(1, &t);
        gl.BindTexture(GL_TEXTURE_2D, t);
        gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        return t;
    }

    void resize(Buffer& b, int w, int h, bool is_float) {
        if (b.fbo && b.w == w && b.h == h) return;
        drop(b);
        b.w = w;
        b.h = h;
        b.texture = texture();
        gl.GenFramebuffers(1, &b.fbo);
        gl.BindFramebuffer(GL_FRAMEBUFFER, b.fbo);
        for (bool f : {is_float && float_buffers_, false}) {
            gl.TexImage2D(GL_TEXTURE_2D, 0, f ? static_cast<GLint>(kRgba16f) : GL_RGBA, w, h, 0, GL_RGBA,
                          f ? GL_FLOAT : GL_UNSIGNED_BYTE, nullptr);
            gl.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, b.texture, 0);
            if (gl.CheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE) break;
        }
        gl.ClearColor(0, 0, 0, 0);
        gl.Clear(GL_COLOR_BUFFER_BIT);
    }

    void drop(Buffer& b) {
        if (b.fbo) gl.DeleteFramebuffers(1, &b.fbo);
        if (b.texture) gl.DeleteTextures(1, &b.texture);
        b = Buffer();
    }

    GLuint shader(GLenum type, const std::string& src, std::string& err) {
        GLuint s = gl.CreateShader(type);
        const char* p = src.c_str();
        gl.ShaderSource(s, 1, &p, nullptr);
        gl.CompileShader(s);
        GLint ok = 0;
        gl.GetShaderiv(s, GL_COMPILE_STATUS, &ok);
        if (ok) return s;
        char log[2048] = "";
        gl.GetShaderInfoLog(s, sizeof log, nullptr, log);
        err = log[0] ? log : "The effect did not compile, and the driver gives no reason";
        gl.DeleteShader(s);
        return 0;
    }

    GLuint program(const std::string& vs, const std::string& fs, std::string& err) {
        GLuint v = shader(GL_VERTEX_SHADER, vs, err);
        if (!v) return 0;
        GLuint f = shader(GL_FRAGMENT_SHADER, fs, err);
        if (!f) {
            gl.DeleteShader(v);
            return 0;
        }
        GLuint p = gl.CreateProgram();
        gl.AttachShader(p, v);
        gl.AttachShader(p, f);
        gl.BindAttribLocation(p, 0, "tp_position");
        gl.LinkProgram(p);
        gl.DeleteShader(v);
        gl.DeleteShader(f);
        GLint ok = 0;
        gl.GetProgramiv(p, GL_LINK_STATUS, &ok);
        if (ok) return p;
        char log[2048] = "";
        gl.GetProgramInfoLog(p, sizeof log, nullptr, log);
        err = log[0] ? log : "The effect did not link";
        gl.DeleteProgram(p);
        return 0;
    }

    void quad(GLuint prog, GLuint tex, float sx, float sy, float ox, float oy) {
        gl.UseProgram(prog);
        gl.ActiveTexture(GL_TEXTURE0);
        gl.BindTexture(GL_TEXTURE_2D, tex);
        gl.Uniform1i(gl.GetUniformLocation(prog, "image"), 0);
        gl.Uniform4f(gl.GetUniformLocation(prog, "area"), sx, sy, ox, oy);
        gl.DrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }

    // Uploads rows of values as a grey picture (or red and green, for channels).
    void upload(GLuint tex, int w, int h, const std::vector<float>& rgba) {
        gl.ActiveTexture(GL_TEXTURE0);
        gl.BindTexture(GL_TEXTURE_2D, tex);
        if (es3_) {
            gl.TexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(kRgba16f), w, h, 0, GL_RGBA, GL_FLOAT, rgba.data());
        } else {
            bytes_.resize(rgba.size());
            for (size_t i = 0; i < rgba.size(); ++i)
                bytes_[i] = static_cast<Uint8>(std::max(0.0f, std::min(1.0f, rgba[i])) * 255.0f + 0.5f);
            gl.TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, bytes_.data());
        }
    }

    void put(size_t pixel, float r, float g, float b) {
        pixels_[pixel * 4] = r;
        pixels_[pixel * 4 + 1] = g;
        pixels_[pixel * 4 + 2] = b;
        pixels_[pixel * 4 + 3] = 1;
    }

    void upload_audio(const AudioView& audio, const std::vector<float>& left, const std::vector<float>& right) {
        for (auto& in : effect_.inputs) {
            auto it = inputs_.find(in.name);
            if (it == inputs_.end() || in.name == "message") continue;
            int w, h = 2;
            if (in.type == "image") {
                w = std::max<int>(1, static_cast<int>(audio.levels.size()));
                h = 1;
                pixels_.assign(static_cast<size_t>(w) * 4, 0.0f);
                for (size_t c = 0; c < audio.levels.size(); ++c)
                    put(c, audio.levels[c], c < audio.pitches.size() ? audio.pitches[c] : 0.5f, 0);
            } else {
                bool wave = in.type == "audio";
                w = wave ? kWaveColumns : kSpectrumColumns;
                if (in.max > 0) w = std::min(w, in.max);
                pixels_.assign(static_cast<size_t>(w) * 8, 0.0f);
                for (int row = 0; row < 2; ++row) {
                    const std::vector<float>& from = wave ? (row ? audio.right : audio.left) : (row ? right : left);
                    // The wave's newest part, two samples a column; the whole spectrum.
                    size_t span = wave ? kWaveColumns * 2 : from.size(), base = from.size() - span;
                    for (int x = 0; x < w; ++x) {
                        size_t a = base + span * static_cast<size_t>(x) / static_cast<size_t>(w);
                        size_t b = std::max(a + 1, base + span * static_cast<size_t>(x + 1) / static_cast<size_t>(w));
                        float sum = 0;
                        for (size_t i = a; i < b; ++i) sum += from[i];
                        float v = sum / static_cast<float>(b - a);
                        if (wave) v = 0.5f + 0.5f * v;
                        put(static_cast<size_t>(row * w + x), v, v, v);
                    }
                }
            }
            sizes_[in.name] = {w, h};
            upload(it->second, w, h, pixels_);
        }
    }

    GLint loc(const std::string& name) {
        auto it = locations_.find(name);
        if (it != locations_.end()) return it->second;
        return locations_[name] = gl.GetUniformLocation(program_, name.c_str());
    }

    void bind(int unit, const std::string& name, GLuint tex, int w, int h) {
        gl.ActiveTexture(static_cast<GLenum>(GL_TEXTURE0 + unit));
        gl.BindTexture(GL_TEXTURE_2D, tex);
        gl.Uniform1i(loc(name), unit);
        gl.Uniform2f(loc("tpsize_" + name), static_cast<float>(w), static_cast<float>(h));
    }

    void set_uniforms(int pass, int w, int h, double t, double dt) {
        gl.Uniform1i(loc("PASSINDEX"), pass);
        gl.Uniform1i(loc("FRAMEINDEX"), frame_);
        gl.Uniform2f(loc("RENDERSIZE"), static_cast<float>(w), static_cast<float>(h));
        gl.Uniform1f(loc("TIME"), static_cast<float>(t));
        gl.Uniform1f(loc("TIMEDELTA"), static_cast<float>(frame_ ? dt : 0));
        time_t now = time(nullptr);
        tm lt;
        localtime_r(&now, &lt);
        gl.Uniform4f(loc("DATE"), static_cast<float>(lt.tm_year + 1900), static_cast<float>(lt.tm_mon + 1),
                     static_cast<float>(lt.tm_mday), static_cast<float>(lt.tm_hour * 3600 + lt.tm_min * 60 + lt.tm_sec));
        int unit = 0;
        for (auto& in : effect_.inputs) {
            auto it = inputs_.find(in.name);
            if (it != inputs_.end()) bind(unit++, in.name, it->second, sizes_[in.name].first, sizes_[in.name].second);
            else if (in.type == "float") gl.Uniform1f(loc(in.name), in.value[0]);
            else if (in.type == "point2D") gl.Uniform2f(loc(in.name), in.value[0], in.value[1]);
            else if (in.type == "color") gl.Uniform4f(loc(in.name), in.value[0], in.value[1], in.value[2], in.value[3]);
            else gl.Uniform1i(loc(in.name), static_cast<int>(in.value[0]));
        }
        for (auto& p : effect_.passes) {
            if (p.target.empty()) continue;
            Buffer& b = targets_[p.target];
            if (!b.texture) resize_quietly(b);
            bind(unit++, p.target, b.texture, b.w, b.h);
        }
    }

    // Before a target's first picture, effects read black from it.
    void resize_quietly(Buffer& b) {
        b.texture = texture();
        const Uint8 black[4] = {0, 0, 0, 0};
        gl.TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, black);
        b.w = b.h = 1;
    }

    void unload() {
        if (program_) gl.DeleteProgram(program_);
        program_ = 0;
        for (auto& kv : inputs_) gl.DeleteTextures(1, &kv.second);
        for (auto& kv : targets_) drop(kv.second);
        for (auto& kv : spares_) drop(kv.second);
        inputs_.clear();
        targets_.clear();
        spares_.clear();
        sizes_.clear();
        locations_.clear();
    }

    void shutdown() {
        if (!context_) return;
        SDL_GL_SetSwapInterval(old_interval_);
        SDL_GL_DeleteContext(context_);  // frees everything made in it
        context_ = nullptr;
        if (old_context_) SDL_GL_MakeCurrent(window_, old_context_);
    }

    Gl gl;
    decltype(&::glScissor) scissor_ = nullptr;
    SDL_Window* window_ = nullptr;
    SDL_GLContext context_ = nullptr, old_context_ = nullptr;
    int old_interval_ = 0;
    bool es3_ = false, float_buffers_ = false, vsync_ = false;
    GLuint quad_ = 0, copy_ = 0, text_ = 0, text_tex_ = 0, program_ = 0;
    int text_w_ = 0, text_h_ = 0, frame_ = 0;
    IsfEffect effect_;
    std::map<std::string, GLuint> inputs_;
    std::map<std::string, std::pair<int, int>> sizes_;
    std::map<std::string, Buffer> targets_, spares_;  // the last finished picture, and the one being drawn
    std::map<std::string, GLint> locations_;
    std::vector<float> pixels_;
    std::vector<Uint8> bytes_;
    std::vector<Uint8> capture_;
};

// ---- the screen --------------------------------------------------------

struct EffectFile {
    std::string name, path;  // name without .fs
};

// The fonts in a folder, for the scrollers.
std::vector<std::string> find_fonts(const std::string& dir) {
    std::vector<std::string> out;
    DIR* d = opendir(dir.c_str());
    if (!d) return out;
    while (dirent* e = readdir(d)) {
        std::string f = e->d_name, ext = extension_of(f);
        if (f[0] != '.' && (ext == "otf" || ext == "ttf" || ext == "bmp")) out.push_back(dir + "/" + f);
    }
    closedir(d);
    std::sort(out.begin(), out.end());
    return out;
}

void find_effects(const std::string& dir, std::map<std::string, std::string>& out) {
    DIR* d = opendir(dir.c_str());
    if (!d) return;
    while (dirent* e = readdir(d)) {
        std::string f = e->d_name;
        if (f.size() > 3 && f[0] != '.' && f.compare(f.size() - 3, 3, ".fs") == 0) out[f.substr(0, f.size() - 3)] = dir + "/" + f;
    }
    closedir(d);
}

// What a scroller says about a tune: title, artist, and what the artist wrote
// in the notes and the instrument names.
std::string scroll_text(const std::string& path, int subsong) {
    std::string err, out;
    // UADE tunes store no notes, and asking would start another helper program.
    Details d;
    if (family_of(path) == Family::Uade) return "";
    std::string local = vfs_local(path, &err);
    if (local.empty() || !read_details(local, subsong, d, err, find_m3u(path))) return "";
    for (auto& section : d.notes) {
        std::string words;
        for (auto& line : section.lines) words += line + " ";
        // One space between words, and no long rulers such as "----------".
        std::string tidy;
        for (char c : words) {
            size_t n = tidy.size();
            if (c == ' ' && (n == 0 || tidy[n - 1] == ' ')) continue;
            bool letter = isalnum(static_cast<unsigned char>(c)) || (c & 0x80);
            if (!letter && n >= 3 && tidy[n - 1] == c && tidy[n - 2] == c && tidy[n - 3] == c) continue;
            tidy += c;
        }
        if (tidy.size() > 1) out += tidy + " \xe2\x98\x85  ";
    }
    return out;
}

std::string read_file(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

class VisualizerScreen : public Screen {
public:
    explicit VisualizerScreen(App& app) : Screen(app) {
        app.power().set(Power::Full);  // before compiling, which is work too
        app.player().start_view();
        std::string own = app.data_dir() + "/shaders";
        mkdir(own.c_str(), 0755);
        std::map<std::string, std::string> found;
        find_effects(app.shader_dir(), found);
        find_effects(own, found);  // the user's version of a built-in effect wins
        fonts_ = find_fonts(own);
        if (fonts_.empty()) fonts_ = find_fonts(app.shader_dir());
        for (auto& kv : found) effects_.push_back({kv.first, kv.second});
        std::string wanted = app.db().get_setting("viz_effect");
        if (wanted.empty()) wanted = "Neon Bloom";
        for (size_t i = 0; i < effects_.size(); ++i)
            if (effects_[i].name == wanted) current_ = static_cast<int>(i);
        scale_ = app.setting_int("viz_scale", 1);
        scale_ = std::max(0, std::min(3, scale_));
        text_ = std::max(0, std::min(2, app.setting_int("viz_text", 2)));
        if (!runner_.init(app.gfx().window(), failure_)) failure_ = "This device can't show the visualizer. " + failure_;
        else if (effects_.empty()) failure_ = "No effects found in " + app.shader_dir();
        else load();
        show_bars();
    }

    ~VisualizerScreen() override {
        app.player().stop_view();
        if (reader_.joinable()) reader_.join();
        log_rate();
        if (runner_.ready()) runner_.begin();
    }

    bool uses_gpu() const override { return runner_.ready(); }
    bool animated() const override { return true; }

    void key(Btn b) override {
        Player& p = app.player();
        switch (b) {
            case Btn::B: app.pop(); return;
            case Btn::A: p.toggle_pause(); break;
            case Btn::Left: step(-1); break;
            case Btn::Right: step(+1); break;
            case Btn::L1: case Btn::R1: case Btn::L2: case Btn::R2:
                if (!app.skip(b)) note_ = "End of the queue";
                break;
            case Btn::Down: set_scale(scale_ - 1); break;
            case Btn::Up: set_scale(scale_ + 1); break;
            case Btn::X:
                text_ = (text_ + 2) % 3;
                app.set_setting_int("viz_text", text_);
                break;
            default: break;
        }
        show_bars();
    }

    // Used under a menu, and when there is no OpenGL.
    void draw(Gfx& g, double) override {
        g.fill(0, 0, g.w(), g.h(), {0, 0, 0});
        if (!runner_.ready()) draw_failure(g);
    }
    std::string hints() override { return "B Back"; }

    void render(double) override {
        double now = monotonic_seconds();
        lap_ = drawn_ > 0 ? drawn_ : now;  // since the last picture, the rest of the app ran
        lap(Rest);
        if (!runner_.vsync() && now - last_ < 1.0 / 61) {  // no display timing: hold it at 60
            SDL_Delay(static_cast<Uint32>((1.0 / 60 - (now - last_)) * 1000));
            now = lap_ = monotonic_seconds();
        }
        double dt = last_ > 0 ? now - last_ : 0;
        if (dt > 0.5) {  // back from a menu or a dark screen
            log_rate();
            dt = 1.0 / 60;
        }
        last_ = now;
        measure(now);
        const double step = even_step(now);

        app.player().audio_view(audio_, kFftSize);
        left_.update(audio_.left, dt, left_bins_);
        right_.update(audio_.right, dt, right_bins_);
        if (audio_.levels.empty()) split_spectrum();
        // No music, no movement: slow down to a stop, and pick up again quickly.
        float peak = 0;
        for (size_t i = 0; i < audio_.left.size(); ++i)
            peak = std::max(peak, std::max(std::fabs(audio_.left[i]), std::fabs(audio_.right[i])));
        if (peak > 0.002f) heard_ = now;
        double pace = now - heard_ < 0.4 ? 1 : 0;
        pace_ += (pace - pace_) * std::min(1.0, dt * (pace > 0 ? 12 : 5));
        if (pace == 0 && pace_ < 0.01) pace_ = 0;
        dt = step * pace_;
        time_ += dt;
        lap(Sound);

        runner_.begin();
        if (runner_.wants_message()) update_message();
        runner_.draw(audio_, left_bins_, right_bins_, time_, dt, kScales[scale_]);
        lap(Effect);
        draw_text(now);
        lap(Text);
        if (!picture_.empty()) {
            saved_ = runner_.save(picture_);
            picture_.clear();
        }
        if (app.recorder().active()) runner_.capture(app.recorder());
        runner_.swap();
        lap(Swap);
        drawn_ = lap_;
    }

    bool save_picture(const std::string& bmp) override {
        picture_ = bmp;
        render(0);
        return saved_;
    }

private:
    // Some formats don't tell how loud each channel is. Effects that draw the
    // channels then get eight slices of the spectrum, low to high.
    void split_spectrum() {
        const size_t slices = 8, n = std::min(left_bins_.size(), right_bins_.size());
        audio_.levels.assign(slices, 0.0f);
        audio_.pitches.resize(slices);
        // Each slice covers the same number of octaves.
        auto edge = [&](size_t s) { return static_cast<size_t>(std::lround(std::pow(n, static_cast<double>(s) / slices))); };
        for (size_t s = 0; s < slices; ++s) {
            size_t from = s ? edge(s) : 0, to = edge(s + 1);
            for (size_t i = from; i < to; ++i)
                audio_.levels[s] = std::max(audio_.levels[s], std::max(left_bins_[i], right_bins_[i]));
            audio_.pitches[s] = (static_cast<float>(s) + 0.5f) / static_cast<float>(slices);
        }
    }

    // Reads the tune's notes on a thread of its own, as that opens the file
    // again, and hands the effect the text when it is there.
    void update_message() {
        const NowPlaying* np = app.player().current();
        std::string key = np ? np->path + "#" + std::to_string(np->subsong) : "";
        if (key != message_key_ && !reading_) {
            if (reader_.joinable()) reader_.join();
            message_key_ = key;
            notes_.clear();
            message_shown_ = false;
            if (np) {
                reading_ = true;
                reader_ = std::thread([this, path = np->path, subsong = np->subsong] {
                    notes_ = scroll_text(path, subsong);
                    reading_ = false;
                });
            }
        }
        if (message_shown_ || reading_) return;
        std::string text = "TrackerPals";
        if (np && key == message_key_) {
            text = np->song->title;
            if (!np->song->author.empty()) text += "  by  " + np->song->author;
            text += "  \xe2\x98\x85  ";
            if (!notes_.empty()) text += notes_;
            else text += np->song->format + ", " + std::to_string(np->song->channel_names.size()) + " channels  \xe2\x98\x85  ";
        }
        // Any font but the last one.
        if (!fonts_.empty()) {
            size_t n = fonts_.size(), skip = font_ < n && n > 1 ? 1 : 0;
            font_ = (font_ < n ? font_ + skip : 0) + std::random_device()() % (n - skip);
            font_ %= n;
            fprintf(stderr, "visualizer: text in %s\n", fonts_[font_].c_str());
        }
        runner_.set_message(app.gfx().text_strip(text, fonts_.empty() ? "" : fonts_[font_], kGap));
        message_shown_ = true;
        time_ = 0;  // it starts at the right edge
    }

    // Where a frame's time goes, for the log. Swap is the wait for the GPU and
    // the display.
    enum Stage { Rest, Sound, Effect, Text, Swap, kStages };
    void lap(Stage s) {
        double now = monotonic_seconds();
        spent_[s] += now - lap_;
        lap_ = now;
    }

    void show_bars() { bars_until_ = monotonic_seconds() + kBarSeconds; }

    void step(int by) {
        int n = static_cast<int>(effects_.size());
        if (!n || !runner_.ready()) return;
        current_ = (current_ + by + n) % n;
        load();
        app.db().set_setting("viz_effect", effects_[static_cast<size_t>(current_)].name);
    }

    void set_scale(int s) {
        s = std::max(0, std::min(3, s));
        if (s == scale_) return;
        log_rate();
        scale_ = s;
        app.set_setting_int("viz_scale", scale_);
    }

    void load() {
        log_rate();
        const EffectFile& e = effects_[static_cast<size_t>(current_)];
        runner_.begin();
        failure_.clear();
        std::string err, vs = e.path.substr(0, e.path.size() - 3) + ".vs";
        if (!runner_.load(read_file(e.path), read_file(vs), err)) {
            failure_ = err;
            fprintf(stderr, "visualizer: %s: %s\n", e.path.c_str(), err.c_str());
        }
        message_shown_ = false;  // the new effect has no text yet
        if (runner_.wants_message()) {
            Gfx::TextStrip empty;
            empty.width = 64;
            empty.rows = 1;
            empty.pixels.assign(64 * Gfx::kTextStripH * 4, 0);
            runner_.set_message(empty);
        }
        drawn_ = 0;
        last_ = 0;  // the time compiling took isn't part of the animation
        time_ = 0;
    }

    // How far the animation moves on for this picture. The display shows pictures
    // at even times, but this code runs a little early or late each time, and
    // moving by that would make steady motion shake. So count whole display
    // periods, and follow the real clock slowly.
    double even_step(double now) {
        if (std::fabs(now - clock_) > 0.3) {  // the start, or back from a pause
            clock_ = now;
            return period_;
        }
        double periods = std::max(1.0, std::round((now - clock_) / period_));
        double late = now - clock_ - periods * period_;
        double step = std::max(0.0, periods * period_ + late * 0.05);
        period_ = std::max(1.0 / 125, std::min(1.0 / 25, period_ + late / periods * 0.01));
        clock_ += step;
        return step;
    }

    // Frames per second over the last half second, and since the effect started.
    void measure(double now) {
        if (count_ == 0) {
            first_ = window_start_ = now;
            std::fill(spent_, spent_ + kStages, 0.0);
            slowest_ = 0;
        } else {
            slowest_ = std::max(slowest_, now - latest_);
        }
        ++count_;
        ++window_count_;
        if (now - first_ < 1) first_second_ = count_;
        if (now - window_start_ >= 0.5) {
            rate_ = (window_count_ - 1) / (now - window_start_);
            window_start_ = now;
            window_count_ = 1;
            mhz_ = app.power().cpu_mhz();
        }
        latest_ = now;
    }

    // Into the log on the card, so speeds can be compared later.
    void log_rate() {
        if (count_ > 60 && !effects_.empty()) {
            const NowPlaying* np = app.player().current();
            std::string tune = !np ? "no tune" : np->song->format + " with " + count_of(static_cast<long>(np->song->channel_names.size()), "channel", "channels");
            if (np && app.player().paused()) tune += ", paused";
            double ms = 1000.0 / count_;
            fprintf(stderr,
                    "visualizer: %s at %dx%d: %.1f fps for %.0f s, first second %d fps, slowest frame %.0f ms, %s, %s, text %d; "
                    "ms a frame: app %.1f, sound %.1f, effect %.1f, text %.1f, display %.1f\n",
                    effects_[static_cast<size_t>(current_)].name.c_str(), runner_.out_w, runner_.out_h,
                    (count_ - 1) / (latest_ - first_), latest_ - first_, first_second_, slowest_ * 1000,
                    app.power().speeds().c_str(), tune.c_str(), text_, spent_[Rest] * ms, spent_[Sound] * ms,
                    spent_[Effect] * ms, spent_[Text] * ms, spent_[Swap] * ms);
        }
        count_ = window_count_ = 0;
        rate_ = 0;
    }

    void draw_failure(Gfx& g) {
        g.text(20, 60, "This effect can't run", 20, theme::DANGER, Align::Left, 1);
        std::stringstream ss(failure_);
        std::string line;
        int y = 96, columns = g.mono_columns(14, g.w() - 40);
        while (std::getline(ss, line) && y < g.h() - 60)
            for (size_t i = 0; i < line.size() && y < g.h() - 60; i += static_cast<size_t>(columns), y += 20)
                g.mono_text(20, y, line.substr(i, static_cast<size_t>(columns)), 14, theme::TEXT);
    }

    void draw_text(double now) {
        Gfx& g = app.gfx();
        bool bars = now < bars_until_;
        if (!bars) note_.clear();
        char rate[64] = "";
        if (text_ == 2 || bars) snprintf(rate, sizeof rate, "%dx%d  %.0f fps", runner_.out_w, runner_.out_h, rate_);
        if (rate[0] && mhz_ > 0) snprintf(rate + strlen(rate), sizeof rate - strlen(rate), "  %d MHz", mhz_);
        const NowPlaying* np = app.player().current();
        std::string title = np ? np->song->title : "Nothing playing", artist = np ? np->song->author : "";
        if (!note_.empty()) title = note_, artist.clear();
        else if (app.player().paused()) title += "  (paused)";
        bool tune = text_ > 0 || bars;
        std::string key = std::string(bars ? "1" : "0") + std::to_string(text_) + rate + "|" + title + "|" + artist + "|" +
                          std::to_string(current_) + failure_;
        bool changed = key != text_key_;
        const int top = 34, bottom = bars ? 72 : 50;
        if (changed) {
            text_key_ = key;
            g.fill(0, 0, g.w(), g.h(), {0, 0, 0});
            if (rate[0]) g.text(g.w() - 10, 8, rate, 15, theme::ACCENT, Align::Right);
            if (bars && !effects_.empty()) {
                std::string n = std::to_string(current_ + 1) + "/" + std::to_string(effects_.size());
                int w = g.text(10, 8, n, 15, theme::TEXT_DIM);
                g.text_fit(20 + w, 5, g.w() - 300 - w, effects_[static_cast<size_t>(current_)].name, 19, theme::TEXT, -1, 1);
            }
            if (tune) {
                int y = g.h() - bottom + (artist.empty() ? 16 : 3);
                g.text_fit(10, y, g.w() - 20, title, 18, theme::TEXT, -1, 1);
                g.text_fit(10, y + 23, g.w() - 20, artist, 15, theme::TEXT_DIM, -1, 2);
            }
            if (bars)
                app.draw_hints(g, "\xe2\x86\x90\xe2\x86\x92 Effect   \xe2\x86\x91\xe2\x86\x93 Sharpness   X Text   A Pause   L1/R1 Track   L2/R2 Subsong   B Back",
                               g.h() - 24);
            if (!failure_.empty()) draw_failure(g);
        }
        SDL_Surface* s = g.surface();
        if (!failure_.empty()) {
            runner_.overlay(s, 0, s->h, 0.3f, changed);
            return;
        }
        if (rate[0]) runner_.overlay(s, 0, g.to_pixels(top), bars ? 0.35f : 1.0f, changed);
        if (tune) {
            int y = g.to_pixels(g.h() - bottom);
            runner_.overlay(s, y, s->h - y, bars ? 0.35f : 0.6f, changed);
        }
    }

    static const int kGap = 13 * Gfx::kTextStripH;  // before the text comes round again: about a screenful
    std::vector<std::string> fonts_;                // for the scrollers; empty: the app's own
    size_t font_ = static_cast<size_t>(-1);         // the one in use
    double clock_ = -1, period_ = 1.0 / 60;         // for even_step()
    double heard_ = -1, pace_ = 0;                  // when there was last sound; how fast effects move, 0 to 1
    std::thread reader_;
    std::atomic<bool> reading_{false};
    std::string notes_, message_key_;  // notes_ is the thread's while reading_
    bool message_shown_ = false;
    EffectRunner runner_;
    std::vector<EffectFile> effects_;
    int current_ = 0, scale_ = 1;
    int text_ = 2;  // what stays on screen: 2 the tune and the frame rate, 1 the tune, 0 nothing
    bool saved_ = false;
    std::string failure_, note_, text_key_, picture_;
    double bars_until_ = 0, last_ = 0, time_ = 0;
    double first_ = 0, latest_ = 0, window_start_ = 0, rate_ = 0;
    double spent_[kStages] = {}, lap_ = 0, drawn_ = 0, slowest_ = 0;
    int mhz_ = 0;  // the CPU
    int count_ = 0, window_count_ = 0, first_second_ = 0;
    AudioView audio_;
    Spectrum left_, right_;
    std::vector<float> left_bins_, right_bins_;
};

}  // namespace

std::unique_ptr<Screen> make_visualizer(App& app) { return std::unique_ptr<Screen>(new VisualizerScreen(app)); }

}  // namespace tp
