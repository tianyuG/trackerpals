#include "gfx.h"

#include <algorithm>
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
#ifdef TP_SDL2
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
#else
    SDL_EnableKeyRepeat(300, 70);
    video_ = SDL_SetVideoMode(640, 480, 32, SDL_HWSURFACE);
    if (!video_) {
        err = SDL_GetError();
        return false;
    }
    screen_ = SDL_CreateRGBSurface(SDL_HWSURFACE, 640, 480, 32, 0, 0, 0, 0);
#endif
    if (TTF_Init() < 0) {
        err = TTF_GetError();
        return false;
    }
    if (!font(16, false)) {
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
    for (auto& kv : mono_fonts_) TTF_CloseFont(kv.second);
    if (TTF_WasInit()) TTF_Quit();
#ifdef TP_SDL2
    if (texture_) SDL_DestroyTexture(texture_);
    if (renderer_) SDL_DestroyRenderer(renderer_);
    if (window_) SDL_DestroyWindow(window_);
#endif
    SDL_Quit();
}

void Gfx::present() {
#ifdef TP_SDL2
    int w = 0, h = 0;
    SDL_GetRendererOutputSize(renderer_, &w, &h);
    SDL_Rect dst = {(w - screen_->w) / 2, (h - screen_->h) / 2, screen_->w, screen_->h};
    SDL_UpdateTexture(texture_, nullptr, screen_->pixels, screen_->pitch);
    SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 255);
    SDL_RenderClear(renderer_);
    SDL_RenderCopy(renderer_, texture_, nullptr, &dst);
    SDL_RenderPresent(renderer_);
#else
    SDL_BlitSurface(screen_, nullptr, video_, nullptr);
    SDL_Flip(video_);
#endif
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
#ifdef TP_SDL2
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
#else
    const SDL_PixelFormat* f = screen_->format;
    for (int yy = y0; yy < y1; ++yy) {
        Uint32* row = reinterpret_cast<Uint32*>(static_cast<Uint8*>(screen_->pixels) + yy * screen_->pitch);
        for (int xx = x0; xx < x1; ++xx) {
            Uint8 r, g, b;
            SDL_GetRGB(row[xx], f, &r, &g, &b);
            r = static_cast<Uint8>(r + ((c.r - r) * alpha >> 8));
            g = static_cast<Uint8>(g + ((c.g - g) * alpha >> 8));
            b = static_cast<Uint8>(b + ((c.b - b) * alpha >> 8));
            row[xx] = SDL_MapRGB(f, r, g, b);
        }
    }
#endif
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
    std::string path = font_dir_ + (face == 2 ? "/DejaVuSansMono.ttf" : face == 1 ? "/DejaVuSans-Bold.ttf" : "/DejaVuSans.ttf");
    TTF_Font* f = TTF_OpenFont(path.c_str(), font_px(size));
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

int Gfx::text(int x, int y, const std::string& s, int size, Color c, Align a, bool bold) {
    if (s.empty()) return 0;
    SDL_Surface* surf = rendered(s, size, c, bold);
    if (!surf) return 0;
    int sx = px(x);
    if (a == Align::Center) sx -= surf->w / 2;
    if (a == Align::Right) sx -= surf->w;
    SDL_Rect dst = {static_cast<Sint16>(sx), static_cast<Sint16>(px(y)), 0, 0};
    SDL_BlitSurface(surf, nullptr, screen_, &dst);
    return units(surf->w);
}

void Gfx::mono_text(int x, int y, const std::string& s, int size, Color c) {
    if (s.empty()) return;
    SDL_Surface* surf = rendered(s, size, c, 2);
    if (!surf) return;
    SDL_Rect dst = {static_cast<Sint16>(px(x)), static_cast<Sint16>(px(y)), 0, 0};
    SDL_BlitSurface(surf, nullptr, screen_, &dst);
}

int Gfx::mono_columns(int size, int w) {
    int cw = 0, ch = 0;
    TTF_Font* f = font(size, 2);
    if (f) TTF_SizeUTF8(f, "0000000000", &cw, &ch);
    return cw > 0 ? std::max(1, px(w) * 10 / cw) : 40;
}

int Gfx::text_width(const std::string& s, int size, bool bold) {
    int w = 0, h = 0;
    TTF_Font* f = font(size, bold);
    if (f && !s.empty()) TTF_SizeUTF8(f, s.c_str(), &w, &h);
    return units(w);
}

int Gfx::line_height(int size, bool bold) {
    TTF_Font* f = font(size, bold);
    return f ? units(TTF_FontHeight(f)) : size;
}

std::string Gfx::ellipsize(const std::string& s, int size, int max_w, bool bold) {
    if (text_width(s, size, bold) <= max_w) return s;
    std::string t = s;
    while (!t.empty()) {
        // drop one UTF-8 character
        size_t i = t.size() - 1;
        while (i > 0 && (static_cast<unsigned char>(t[i]) & 0xC0) == 0x80) --i;
        t.erase(i);
        if (text_width(t + "…", size, bold) <= max_w) return t + "…";
    }
    return "";
}

void Gfx::text_fit(int x, int y, int max_w, const std::string& s, int size, Color c, double scroll_t, bool bold) {
    int w = text_width(s, size, bold);
    if (w <= max_w || scroll_t < 0) {
        text(x, y, w <= max_w ? s : ellipsize(s, size, max_w, bold), size, c, Align::Left, bold);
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
                  static_cast<Uint16>(px(line_height(size, bold) + 4))};
    SDL_Rect inter;
    // intersect with the current clip
    int x0 = std::max<int>(r.x, old.x), y0 = std::max<int>(r.y, old.y);
    int x1 = std::min<int>(r.x + r.w, old.x + old.w), y1 = std::min<int>(r.y + r.h, old.y + old.h);
    inter = {static_cast<Sint16>(x0), static_cast<Sint16>(y0), static_cast<Uint16>(std::max(0, x1 - x0)),
             static_cast<Uint16>(std::max(0, y1 - y0))};
    SDL_SetClipRect(screen_, &inter);
    text(x - offset, y, s, size, c, Align::Left, bold);
    SDL_SetClipRect(screen_, &old);
}

Gfx::Atlas& Gfx::atlas(int size, Color c) {
    auto key = std::make_tuple(size, c.r, c.g, c.b);
    auto it = atlases_.find(key);
    if (it != atlases_.end()) return it->second;
    Atlas& a = atlases_[key];
    TTF_Font* f = mono_fonts_[size];
    if (!f) {
        f = TTF_OpenFont((font_dir_ + "/DejaVuSansMono.ttf").c_str(), font_px(size));
        mono_fonts_[size] = f;
    }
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
#ifdef TP_DEVICE
    // As Onion's display_setScreen: GPIO 4 powers the panel, PWM 0 dims it.
    write_file("/sys/class/gpio/export", "4");
    write_file("/sys/devices/gpiochip0/gpio/gpio4/direction", "out");
    write_file("/sys/devices/gpiochip0/gpio/gpio4/value", on ? "1" : "0");
    write_file("/sys/class/gpio/unexport", "4");
    if (on) {
        const char* pwm = "/sys/devices/soc0/soc/1f003400.pwm/pwm/pwmchip0/";
        write_file((std::string(pwm) + "export").c_str(), "0");
        write_file((std::string(pwm) + "pwm0/enable").c_str(), "0");
        write_file((std::string(pwm) + "pwm0/enable").c_str(), "1");
    }
#elif defined(TP_TRIMUI)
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
