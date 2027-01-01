#include "gfx.h"

#include <algorithm>
#include <memory>
#include <map>
#include <iterator>
#include <fstream>
#include <cmath>
#include <cstdio>
#include <cstring>

#ifdef TP_TRIMUI
#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>
#endif

namespace tp {

namespace {
const size_t kCacheMax = 600;

void write_file(const char* path, const char* value) {
    FILE* f = fopen(path, "w");
    if (!f) return;
    fputs(value, f);
    fclose(f);
}

#ifdef TP_TRIMUI
// Allwinner's display driver.
const unsigned long kDispSetBrightness = 0x102, kDispGetBrightness = 0x103;
const char* const kBacklightFile = "/tmp/trackerpals-backlight";

int disp_ioctl(unsigned long request, int value) {
    int fd = open("/dev/disp", O_RDWR | O_CLOEXEC);
    if (fd < 0) return -1;
    unsigned long args[4] = {0, static_cast<unsigned long>(value), 0, 0};
    int result = ioctl(fd, request, args);
    if (result < 0) perror("backlight");
    close(fd);
    return result;
}
#endif
}  // namespace

#ifdef TP_TRIMUI
void restore_backlight(int level) {
    disp_ioctl(kDispSetBrightness, std::min(255, std::max(1, level)));
    unlink(kBacklightFile);
}
#endif

Color theme::chip_color(const std::string& l) {
    if (l == "MOD") return {70, 130, 220};
    if (l == "XM") return {90, 110, 230};
    if (l == "S3M") return {60, 150, 200};
    if (l == "IT" || l == "MPTM") return {110, 100, 220};
    if (l == "SID" || l == "PSID" || l == "RSID") return {150, 100, 210};
    if (l == "NSF" || l == "NSFE") return {210, 70, 70};
    if (l == "SPC") return {90, 170, 110};
    if (l == "GBS") return {120, 160, 60};
    if (l == "VGM" || l == "VGZ") return {50, 140, 170};
    if (l == "AHX" || l == "HVL") return {200, 120, 60};
    if (l == "YM") return {180, 80, 140};
    if (l == "MP3") return {70, 150, 140};
    return {100, 110, 130};
}

bool Gfx::init(const std::string& font_dir, std::string& err) {
    font_dir_ = font_dir;
    if (SDL_Init(SDL_INIT_VIDEO) < 0) {
        err = SDL_GetError();
        return false;
    }
    SDL_ShowCursor(SDL_DISABLE);
    int sw = 1024, sh = 768;
    Uint32 flags = SDL_WINDOW_SHOWN;
#ifdef TP_TRIMUI
    SDL_DisplayMode mode;
    if (SDL_GetCurrentDisplayMode(0, &mode) == 0 && mode.w > 0 && mode.h > 0) {
        sw = mode.w;
        sh = mode.h;
    }
    flags |= SDL_WINDOW_FULLSCREEN;
#endif
    window_ = SDL_CreateWindow("TrackerPals", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, sw, sh, flags);
    if (window_) renderer_ = SDL_CreateRenderer(window_, -1, 0);
    if (window_ && !renderer_) renderer_ = SDL_CreateRenderer(window_, -1, SDL_RENDERER_SOFTWARE);
    if (!renderer_) {
        err = SDL_GetError();
        return false;
    }
    SDL_GetRendererOutputSize(renderer_, &sw, &sh);
    scale_ = std::min(sw / 640.0, sh / 480.0);
    int w = px(640), h = px(480);
    SDL_RendererInfo info = {};
    SDL_GetRendererInfo(renderer_, &info);
    fprintf(stderr, "video: %s, %s renderer, %dx%d, drawing %dx%d\n", SDL_GetCurrentVideoDriver(), info.name, sw, sh, w, h);
    screen_ = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_RGB888);
    texture_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGB888, SDL_TEXTUREACCESS_STREAMING, w, h);
    if (!screen_ || !texture_) {
        err = SDL_GetError();
        return false;
    }
    if (TTF_Init() < 0) {
        err = TTF_GetError();
        return false;
    }
    if (!font(16, 0)) {
        err = "cannot load fonts from " + font_dir;
        return false;
    }
    return true;
}

void Gfx::shutdown() {
    for (auto& kv : cache_) SDL_FreeSurface(kv.second.first);
    cache_.clear();
    for (auto& kv : atlases_) SDL_FreeSurface(kv.second.glyphs);
    for (auto& kv : fonts_) TTF_CloseFont(kv.second);
    if (TTF_WasInit()) TTF_Quit();
    if (texture_) SDL_DestroyTexture(texture_);
    if (renderer_) SDL_DestroyRenderer(renderer_);
    if (window_) SDL_DestroyWindow(window_);
    SDL_Quit();
}

void Gfx::present() {
    int w = 0, h = 0;
    SDL_GetRendererOutputSize(renderer_, &w, &h);
    SDL_Rect dst = {(w - screen_->w) / 2, (h - screen_->h) / 2, screen_->w, screen_->h};
    SDL_UpdateTexture(texture_, nullptr, screen_->pixels, screen_->pitch);
    SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 255);
    SDL_RenderClear(renderer_);
    SDL_RenderCopy(renderer_, texture_, nullptr, &dst);
    SDL_RenderPresent(renderer_);
}

void Gfx::fill(int x, int y, int w, int h, Color c) {
    if (w <= 0 || h <= 0) return;
    // Scale both edges, so neighbouring shapes meet without gaps.
    int x0 = px(x), y0 = px(y);
    fill_px(x0, y0, std::max(1, px(x + w) - x0), std::max(1, px(y + h) - y0), c);
}

void Gfx::fill_px(int x, int y, int w, int h, Color c) {
    if (w <= 0 || h <= 0) return;
    SDL_Rect r = {static_cast<Sint16>(x), static_cast<Sint16>(y), static_cast<Uint16>(w), static_cast<Uint16>(h)};
    SDL_FillRect(screen_, &r, SDL_MapRGB(screen_->format, c.r, c.g, c.b));
}

void Gfx::blend(int x, int y, int w, int h, Color c, int alpha) {
    SDL_Rect clip;
    SDL_GetClipRect(screen_, &clip);
    int x0 = std::max<int>(px(x), clip.x), y0 = std::max<int>(px(y), clip.y);
    int x1 = std::min<int>(px(x + w), clip.x + clip.w), y1 = std::min<int>(px(y + h), clip.y + clip.h);
    if (x0 >= x1 || y0 >= y1) return;
    SDL_LockSurface(screen_);
    // The surface is always 0x00RRGGBB here; blend red+blue and green together.
    const Uint32 rb = (Uint32(c.r) << 16 | c.b) * alpha, gg = (Uint32(c.g) << 8) * alpha;
    for (int yy = y0; yy < y1; ++yy) {
        Uint32* row = reinterpret_cast<Uint32*>(static_cast<Uint8*>(screen_->pixels) + yy * screen_->pitch);
        for (int xx = x0; xx < x1; ++xx) {
            Uint32 p = row[xx];
            row[xx] = (((p & 0xFF00FF) * (256 - alpha) + rb) >> 8 & 0xFF00FF) |
                      (((p & 0x00FF00) * (256 - alpha) + gg) >> 8 & 0x00FF00);
        }
    }
    SDL_UnlockSurface(screen_);
}

void Gfx::line(int x0, int y0, int x1, int y1, Color c, int thick) {
    x0 = px(x0), y0 = px(y0), x1 = px(x1), y1 = px(y1);
    thick = std::max(1, px(thick));
    int dx = std::abs(x1 - x0), dy = std::abs(y1 - y0);
    int steps = std::max(dx, dy);
    for (int i = 0; i <= steps; ++i) {
        int x = steps ? x0 + (x1 - x0) * i / steps : x0;
        int y = steps ? y0 + (y1 - y0) * i / steps : y0;
        fill_px(x - thick / 2, y - thick / 2, thick, thick, c);
    }
}

void Gfx::triangle(int x0, int y0, int x1, int y1, int x2, int y2, Color c) {
    x0 = px(x0), y0 = px(y0), x1 = px(x1), y1 = px(y1), x2 = px(x2), y2 = px(y2);
    int ymin = std::min({y0, y1, y2}), ymax = std::max({y0, y1, y2});
    for (int y = ymin; y <= ymax; ++y) {
        int xs[3], n = 0;
        int px[3] = {x0, x1, x2}, py[3] = {y0, y1, y2};
        for (int e = 0; e < 3; ++e) {
            int ax = px[e], ay = py[e], bx = px[(e + 1) % 3], by = py[(e + 1) % 3];
            if ((y >= ay && y < by) || (y >= by && y < ay)) xs[n++] = ax + (y - ay) * (bx - ax) / (by - ay);
        }
        if (n >= 2) {
            int a = std::min(xs[0], xs[1]), b = std::max(xs[0], xs[1]);
            fill_px(a, y, b - a + 1, 1, c);
        }
    }
}

void Gfx::clip(int x, int y, int w, int h) {
    int x0 = px(x), y0 = px(y);
    SDL_Rect r = {static_cast<Sint16>(x0), static_cast<Sint16>(y0), static_cast<Uint16>(std::max(0, px(x + w) - x0)),
                  static_cast<Uint16>(std::max(0, px(y + h) - y0))};
    SDL_SetClipRect(screen_, &r);
}

void Gfx::unclip() { SDL_SetClipRect(screen_, nullptr); }

TTF_Font* Gfx::font(int size, int face) {
    auto key = std::make_pair(size, face);
    auto it = fonts_.find(key);
    if (it != fonts_.end()) return it->second;
    static const char* const kFiles[] = {"Regular", "Bold", "Italic", "BoldItalic", "Regular"};
    std::string path = font_dir_ + "/IosevkaTerm-" + kFiles[face] + ".ttf";
    TTF_Font* f = TTF_OpenFont(path.c_str(), font_px(size) + (face == kSignFace ? kSignLarger : 0));
    fonts_[key] = f;
    return f;
}

SDL_Surface* Gfx::rendered(const std::string& s, int size, Color c, int face) {
    char head[32];
    snprintf(head, sizeof head, "%d/%d/%d/%d/%d|", size, face, c.r, c.g, c.b);
    Key key = head + s;
    auto it = cache_.find(key);
    if (it != cache_.end()) {
        lru_.splice(lru_.begin(), lru_, it->second.second);
        return it->second.first;
    }
    TTF_Font* f = font(size, face);
    if (!f) return nullptr;
    SDL_Color col = {c.r, c.g, c.b, 255};
    SDL_Surface* surf = TTF_RenderUTF8_Blended(f, s.c_str(), col);
    if (!surf) return nullptr;
    lru_.push_front(key);
    cache_[key] = {surf, lru_.begin()};
    while (cache_.size() > kCacheMax) {
        auto& old = cache_[lru_.back()];
        SDL_FreeSurface(old.first);
        cache_.erase(lru_.back());
        lru_.pop_back();
    }
    return surf;
}

int Gfx::text(int x, int y, const std::string& s, int size, Color c, Align a, int face) {
    if (s.empty()) return 0;
    SDL_Surface* surf = rendered(s, size, c, face);
    if (!surf) return 0;
    int sx = px(x);
    if (a == Align::Center) sx -= surf->w / 2;
    if (a == Align::Right) sx -= surf->w;
    SDL_Rect dst = {static_cast<Sint16>(sx), static_cast<Sint16>(px(y)), 0, 0};
    SDL_BlitSurface(surf, nullptr, screen_, &dst);
    return units(surf->w);
}

namespace {
Uint32 code_point(const std::string& s) {
    unsigned char c = s.empty() ? 0 : static_cast<unsigned char>(s[0]);
    int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
    Uint32 v = more == 3 ? c & 7 : more == 2 ? c & 15 : more == 1 ? c & 31 : c;
    for (int i = 1; i <= more && i < static_cast<int>(s.size()); ++i) v = v << 6 | (static_cast<unsigned char>(s[static_cast<size_t>(i)]) & 63);
    return v;
}
}  // namespace

int Gfx::sign(int x, int y, const std::string& ch, int size, Color c, Align a) {
    TTF_Font *small = font(size, 0), *large = font(size, kSignFace);
    SDL_Surface* surf = small && large && !ch.empty() ? rendered(ch, size, c, kSignFace) : nullptr;
    if (!surf) return 0;
    // From the top of a line to the middle of the character.
    auto middle = [&](TTF_Font* f) {
        int x0, x1, y0 = 0, y1 = 0, adv;
        TTF_GlyphMetrics32(f, code_point(ch), &x0, &x1, &y0, &y1, &adv);
        return TTF_FontAscent(f) - (y0 + y1) / 2;
    };
    SDL_Rect dst = {px(x) - (a == Align::Right ? surf->w : a == Align::Center ? surf->w / 2 : 0), px(y) + middle(small) - middle(large), 0, 0};
    SDL_BlitSurface(surf, nullptr, screen_, &dst);
    return units(surf->w);
}

bool Gfx::has_character(const std::string& ch) {
    TTF_Font* f = font(16, 0);
    return f && TTF_GlyphIsProvided32(f, code_point(ch));
}

void Gfx::mono_text(int x, int y, const std::string& s, int size, Color c) {
    if (s.empty()) return;
    SDL_Surface* surf = rendered(s, size, c, 0);
    if (!surf) return;
    SDL_Rect dst = {static_cast<Sint16>(px(x)), static_cast<Sint16>(px(y)), 0, 0};
    SDL_BlitSurface(surf, nullptr, screen_, &dst);
}

namespace {

// A piece of scroll text, RGBA with the colors multiplied by the coverage.
struct Piece {
    int w = 0, h = 0;
    std::vector<Uint8> px;
};

// White letters, or in the colors of `shades`, one RGB per row of the strip,
// where the piece starts at row `top`.
Piece render_piece(TTF_Font* f, const std::string& s, const std::vector<Uint8>& shades, int top) {
    Piece p;
    SDL_Surface* g = TTF_RenderUTF8_Blended(f, s.c_str(), {255, 255, 255, 255});
    if (!g) return p;
    p.w = g->w;
    p.h = g->h;
    p.px.resize(static_cast<size_t>(p.w * p.h * 4));
    Uint8* to = p.px.data();
    for (int y = 0; y < p.h; ++y) {
        const Uint32* row = reinterpret_cast<const Uint32*>(static_cast<const Uint8*>(g->pixels) + y * g->pitch);
        int shade = std::max(0, std::min(static_cast<int>(shades.size()) / 3 - 1, y + top)) * 3;
        for (int x = 0; x < p.w; ++x, to += 4) {
            int a = static_cast<int>(row[x] >> 24);
            for (int c = 0; c < 3; ++c)
                to[c] = static_cast<Uint8>(shades.empty() ? a : a * shades[static_cast<size_t>(shade + c)] / 255);
            to[3] = static_cast<Uint8>(a);
        }
    }
    SDL_FreeSurface(g);
    return p;
}

// A font from tools/fonts/bitmap_fonts.py, scaled to `high` pixels.
struct BitmapFont {
    std::map<Uint32, Piece> glyphs;
    std::vector<Uint8> shades;  // the average color of every row
    bool colored = false;

    bool load(const std::string& bmp, int high) {
        std::ifstream names(bmp.substr(0, bmp.size() - 4) + ".txt");
        std::string chars((std::istreambuf_iterator<char>(names)), std::istreambuf_iterator<char>());
        SDL_Surface* file = SDL_LoadBMP(bmp.c_str());
        SDL_Surface* s = file ? SDL_ConvertSurfaceFormat(file, SDL_PIXELFORMAT_RGB24, 0) : nullptr;
        if (file) SDL_FreeSurface(file);
        if (!s) return false;
        auto at = [&](int x, int y) { return static_cast<const Uint8*>(s->pixels) + y * s->pitch + x * 3; };
        auto clear = [](const Uint8* c) { return c[0] == 255 && c[1] == 0 && c[2] == 255; };
        const int h = s->h - 1;  // the top row holds the marks
        std::vector<double> sums(static_cast<size_t>(high) * 4, 0.0);
        int start = 0;
        for (size_t i = 0; i < chars.size() && h > 0 && start < s->w;) {
            size_t n = 1;
            while (i + n < chars.size() && (static_cast<unsigned char>(chars[i + n]) & 0xC0) == 0x80) ++n;
            int end = start + 1;
            while (end < s->w && clear(at(end, 0))) ++end;
            // Every new pixel is the average of the area it covers.
            Piece g;
            const double step = static_cast<double>(h) / high;
            g.h = high;
            g.w = std::max(1, static_cast<int>(std::lround((end - start) / step)));
            const double across = static_cast<double>(end - start) / g.w;
            g.px.resize(static_cast<size_t>(g.w * g.h * 4));
            for (int y = 0; y < g.h; ++y) {
                for (int x = 0; x < g.w; ++x) {
                    double sum[4] = {0, 0, 0, 0}, x0 = x * across, x1 = x0 + across, y0 = y * step, y1 = y0 + step;
                    for (int v = static_cast<int>(y0); v < h && v < y1; ++v) {
                        for (int u = static_cast<int>(x0); u < end - start && u < x1; ++u) {
                            const Uint8* c = at(start + u, v + 1);
                            if (clear(c)) continue;
                            double part = (std::min(x1, u + 1.0) - std::max(x0, static_cast<double>(u))) *
                                          (std::min(y1, v + 1.0) - std::max(y0, static_cast<double>(v)));
                            for (int k = 0; k < 3; ++k) sum[k] += c[k] * part;
                            sum[3] += 255 * part;
                            colored |= c[0] != 255 || c[1] != 255 || c[2] != 255;
                        }
                    }
                    for (int k = 0; k < 4; ++k) {
                        g.px[static_cast<size_t>((y * g.w + x) * 4 + k)] = static_cast<Uint8>(std::min(255.0, sum[k] / (across * step) + 0.5));
                        sums[static_cast<size_t>(y * 4 + k)] += sum[k];
                    }
                }
            }
            glyphs[code_point(chars.substr(i, n))] = std::move(g);
            i += n;
            start = end;
        }
        SDL_FreeSurface(s);
        for (size_t y = 0; y < static_cast<size_t>(high); ++y)
            for (size_t k = 0; k < 3; ++k)
                shades.push_back(static_cast<Uint8>(sums[y * 4 + 3] > 0 ? std::min(255.0, 255 * sums[y * 4 + k] / sums[y * 4 + 3]) : 255));
        return !glyphs.empty();
    }

    // Old fonts often have capitals only, and no accents.
    const Piece* find(Uint32 c) const {
        static const char plain[] = "AAAAAAACEEEEIIIIDNOOOOO\0OUUUUY\0Saaaaaaaceeeeiiiidnooooo\0ouuuuy\0y";
        auto it = glyphs.find(c);
        if (it == glyphs.end() && c >= 0xC0 && c <= 0xFF && plain[c - 0xC0]) it = glyphs.find(c = static_cast<Uint32>(plain[c - 0xC0]));
        if (it == glyphs.end() && c >= 'a' && c <= 'z') it = glyphs.find(c - 32);
        return it == glyphs.end() ? nullptr : &it->second;
    }
};

}  // namespace

Gfx::TextStrip Gfx::text_strip(const std::string& s, const std::string& font_file, int gap) {
    const int h = kTextStripH;
    TextStrip out;
    BitmapFont bitmap;
    const int high = h - 2;
    const bool old = font_file.size() > 4 && font_file.compare(font_file.size() - 4, 4, ".bmp") == 0 && bitmap.load(font_file, high);
    out.colored = old && bitmap.colored;
    // The largest size that leaves the letters a little air.
    TTF_Font* fonts[2] = {nullptr, TTF_OpenFont((font_dir_ + "/IosevkaTerm-Bold.ttf").c_str(), h * 5 / 6)};
    for (int size = h * 3 / 2; !font_file.empty() && !old && size > 8; --size) {
        fonts[0] = TTF_OpenFont(font_file.c_str(), size);
        if (!fonts[0] || TTF_FontHeight(fonts[0]) <= h - 2) break;
        TTF_CloseFont(fonts[0]);
        fonts[0] = nullptr;
    }
    TTF_Font* main = fonts[0] ? fonts[0] : fonts[1];
    const int baseline = main ? (h - TTF_FontHeight(main)) / 2 + TTF_FontAscent(main) : 0;

    // Characters of the bitmap font one by one, others a word at a time.
    struct Run {
        std::shared_ptr<Piece> own;
        const Piece* image;
        int x, y;
    };
    std::vector<Run> runs;
    int x = 0;
    const int most = kTextStripW * kTextStripRows - gap;
    std::string run;
    TTF_Font* from = nullptr;
    auto flush = [&] {
        int w = 0, unused = 0;
        if (run.empty() || !from) return;
        TTF_SizeUTF8(from, run.c_str(), &w, &unused);
        if (x + w <= most) {
            int y = baseline - TTF_FontAscent(from);
            auto own = std::make_shared<Piece>(render_piece(from, run, out.colored ? bitmap.shades : std::vector<Uint8>(), y - 1));
            runs.push_back({own, own.get(), x, y});
            x += w;
        } else {
            x = most;  // full: nothing more goes in
        }
        run.clear();
    };
    for (size_t i = 0; i < s.size() && x < most;) {
        size_t n = 1;
        while (i + n < s.size() && (static_cast<unsigned char>(s[i + n]) & 0xC0) == 0x80) ++n;
        std::string ch = s.substr(i, n);
        i += n;
        if (old) {
            if (ch == " ") {
                flush();
                x = std::min(most, x + high * 2 / 5);
                continue;
            }
            if (const Piece* g = bitmap.find(code_point(ch))) {
                flush();
                if (x + g->w + 4 > most) break;
                runs.push_back({nullptr, g, x, 1});
                x += g->w + 4;
                continue;
            }
        }
        TTF_Font* f = nullptr;
        for (TTF_Font* one : fonts)
            if (!f && one && TTF_GlyphIsProvided32(one, code_point(ch))) f = one;
        if (!f) f = main, ch = " ";
        if (f != from) flush();
        from = f;
        run += ch;
        if (ch == " ") flush();
    }
    flush();

    const int total = std::max(1, x + gap);
    out.rows = (total + kTextStripW - 1) / kTextStripW;
    const int width = out.width = (total + out.rows - 1) / out.rows;
    out.pixels.assign(static_cast<size_t>(width) * static_cast<size_t>(out.rows * h * 4), 0);
    for (auto& r : runs) {
        for (int y = std::max(0, -r.y); y < r.image->h && y + r.y < h; ++y) {
            const Uint8* px = &r.image->px[static_cast<size_t>(y * r.image->w * 4)];
            for (int c = 0; c < r.image->w && r.x + c < width * out.rows; ++c) {
                int at = r.x + c;
                Uint8* to = &out.pixels[static_cast<size_t>((at / width * h + y + r.y) * width + at % width) * 4];
                for (int k = 0; k < 4; ++k) to[k] = std::max(to[k], px[c * 4 + k]);  // slanted letters may overlap
            }
        }
    }
    for (TTF_Font* f : fonts)
        if (f) TTF_CloseFont(f);
    return out;
}

int Gfx::mono_columns(int size, int w) {
    int cw = 0, ch = 0;
    TTF_Font* f = font(size, 0);
    if (f) TTF_SizeUTF8(f, "0000000000", &cw, &ch);
    return cw > 0 ? std::max(1, px(w) * 10 / cw) : 40;
}

int Gfx::text_width(const std::string& s, int size, int face) {
    int w = 0, h = 0;
    TTF_Font* f = font(size, face);
    if (f && !s.empty()) TTF_SizeUTF8(f, s.c_str(), &w, &h);
    return units(w);
}

int Gfx::line_height(int size, int face) {
    TTF_Font* f = font(size, face);
    return f ? units(TTF_FontHeight(f)) : size;
}

std::string Gfx::ellipsize(const std::string& s, int size, int max_w, int face) {
    if (text_width(s, size, face) <= max_w) return s;
    std::string t = s;
    while (!t.empty()) {
        // drop one UTF-8 character
        size_t i = t.size() - 1;
        while (i > 0 && (static_cast<unsigned char>(t[i]) & 0xC0) == 0x80) --i;
        t.erase(i);
        if (text_width(t + "…", size, face) <= max_w) return t + "…";
    }
    return "";
}

void Gfx::text_fit(int x, int y, int max_w, const std::string& s, int size, Color c, double scroll_t, int face) {
    int w = text_width(s, size, face);
    if (w <= max_w || scroll_t < 0) {
        text(x, y, w <= max_w ? s : ellipsize(s, size, max_w, face), size, c, Align::Left, face);
        return;
    }
    // Marquee: wait, scroll to the end at 40 px/s, wait, jump back.
    double travel = w - max_w;
    double period = 1.5 + travel / 40.0 + 1.5;
    double t = std::fmod(scroll_t, period);
    int offset = t < 1.5 ? 0 : t < 1.5 + travel / 40.0 ? static_cast<int>((t - 1.5) * 40) : static_cast<int>(travel);
    SDL_Rect old;
    SDL_GetClipRect(screen_, &old);
    SDL_Rect r = {static_cast<Sint16>(px(x)), static_cast<Sint16>(px(y - 2)), static_cast<Uint16>(px(max_w)),
                  static_cast<Uint16>(px(line_height(size, face) + 4))};
    SDL_Rect inter;
    // intersect with the current clip
    int x0 = std::max<int>(r.x, old.x), y0 = std::max<int>(r.y, old.y);
    int x1 = std::min<int>(r.x + r.w, old.x + old.w), y1 = std::min<int>(r.y + r.h, old.y + old.h);
    inter = {static_cast<Sint16>(x0), static_cast<Sint16>(y0), static_cast<Uint16>(std::max(0, x1 - x0)),
             static_cast<Uint16>(std::max(0, y1 - y0))};
    SDL_SetClipRect(screen_, &inter);
    text(x - offset, y, s, size, c, Align::Left, face);
    SDL_SetClipRect(screen_, &old);
}

Gfx::Atlas& Gfx::atlas(int size, Color c) {
    auto key = std::make_tuple(size, c.r, c.g, c.b);
    auto it = atlases_.find(key);
    if (it != atlases_.end()) return it->second;
    Atlas& a = atlases_[key];
    TTF_Font* f = font(size, 0);
    if (!f) return a;
    std::string chars;
    for (char ch = 32; ch < 127; ++ch) chars += ch;
    SDL_Color col = {c.r, c.g, c.b, 255};
    a.glyphs = TTF_RenderText_Blended(f, chars.c_str(), col);
    if (a.glyphs) {
        a.w = a.glyphs->w / 95;
        a.h = a.glyphs->h;
        mono_w_[size] = units(a.w);
    }
    return a;
}

int Gfx::mono_width(int size) const {
    auto it = mono_w_.find(size);
    return it == mono_w_.end() ? size * 6 / 10 : it->second;
}

int Gfx::mono(int x, int y, const std::string& s, int size, Color c, Align al) {
    Atlas& a = atlas(size, c);
    if (!a.glyphs) return 0;
    int total = a.w * static_cast<int>(s.size());
    int sx = px(x), sy = px(y);
    if (al == Align::Center) sx -= total / 2;
    if (al == Align::Right) sx -= total;
    for (size_t i = 0; i < s.size(); ++i) {
        unsigned char ch = static_cast<unsigned char>(s[i]);
        if (ch < 32 || ch > 126) ch = '?';
        if (ch == ' ') continue;
        SDL_Rect src = {static_cast<Sint16>((ch - 32) * a.w), 0, static_cast<Uint16>(a.w), static_cast<Uint16>(a.h)};
        SDL_Rect dst = {static_cast<Sint16>(sx + static_cast<int>(i) * a.w), static_cast<Sint16>(sy), 0, 0};
        SDL_BlitSurface(a.glyphs, &src, screen_, &dst);
    }
    return units(total);
}

void Gfx::set_backlight(bool on) {
#if   defined(TP_TRIMUI)
    if (on) {
        restore_backlight(backlight_level_);
        return;
    }
    int level = disp_ioctl(kDispGetBrightness, 0);
    if (level > 0) backlight_level_ = level;
    // launch.sh turns the light back on from this file if the app crashes.
    write_file(kBacklightFile, std::to_string(backlight_level_).c_str());
    disp_ioctl(kDispSetBrightness, 0);
#else
    (void)on;
    (void)write_file;
#endif
}

}  // namespace tp
