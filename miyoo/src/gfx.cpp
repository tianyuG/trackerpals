#include "gfx.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace tp {

namespace {
const size_t kCacheMax = 600;

void write_file(const char* path, const char* value) {
    FILE* f = fopen(path, "w");
    if (!f) return;
    fputs(value, f);
    fclose(f);
}
}  // namespace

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
    SDL_EnableKeyRepeat(300, 70);
    video_ = SDL_SetVideoMode(640, 480, 32, SDL_HWSURFACE);
    if (!video_) {
        err = SDL_GetError();
        return false;
    }
    screen_ = SDL_CreateRGBSurface(SDL_HWSURFACE, 640, 480, 32, 0, 0, 0, 0);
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
    TTF_Quit();
    SDL_Quit();
}

void Gfx::present() {
    SDL_BlitSurface(screen_, nullptr, video_, nullptr);
    SDL_Flip(video_);
}

void Gfx::fill(int x, int y, int w, int h, Color c) {
    if (w <= 0 || h <= 0) return;
    SDL_Rect r = {static_cast<Sint16>(x), static_cast<Sint16>(y), static_cast<Uint16>(w), static_cast<Uint16>(h)};
    SDL_FillRect(screen_, &r, SDL_MapRGB(screen_->format, c.r, c.g, c.b));
}

void Gfx::blend(int x, int y, int w, int h, Color c, int alpha) {
    SDL_Rect clip;
    SDL_GetClipRect(screen_, &clip);
    int x0 = std::max<int>(x, clip.x), y0 = std::max<int>(y, clip.y);
    int x1 = std::min<int>(x + w, clip.x + clip.w), y1 = std::min<int>(y + h, clip.y + clip.h);
    if (x0 >= x1 || y0 >= y1) return;
    SDL_LockSurface(screen_);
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
    SDL_UnlockSurface(screen_);
}

void Gfx::line(int x0, int y0, int x1, int y1, Color c, int thick) {
    int dx = std::abs(x1 - x0), dy = std::abs(y1 - y0);
    int steps = std::max(dx, dy);
    for (int i = 0; i <= steps; ++i) {
        int x = steps ? x0 + (x1 - x0) * i / steps : x0;
        int y = steps ? y0 + (y1 - y0) * i / steps : y0;
        fill(x - thick / 2, y - thick / 2, thick, thick, c);
    }
}

void Gfx::triangle(int x0, int y0, int x1, int y1, int x2, int y2, Color c) {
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
            fill(a, y, b - a + 1, 1, c);
        }
    }
}

void Gfx::clip(int x, int y, int w, int h) {
    SDL_Rect r = {static_cast<Sint16>(x), static_cast<Sint16>(y), static_cast<Uint16>(std::max(0, w)),
                  static_cast<Uint16>(std::max(0, h))};
    SDL_SetClipRect(screen_, &r);
}

void Gfx::unclip() { SDL_SetClipRect(screen_, nullptr); }

TTF_Font* Gfx::font(int size, bool bold) {
    auto key = std::make_pair(size, bold);
    auto it = fonts_.find(key);
    if (it != fonts_.end()) return it->second;
    std::string path = font_dir_ + (bold ? "/DejaVuSans-Bold.ttf" : "/DejaVuSans.ttf");
    TTF_Font* f = TTF_OpenFont(path.c_str(), size);
    fonts_[key] = f;
    return f;
}

SDL_Surface* Gfx::rendered(const std::string& s, int size, Color c, bool bold) {
    char head[32];
    snprintf(head, sizeof head, "%d/%d/%d/%d/%d|", size, bold, c.r, c.g, c.b);
    Key key = head + s;
    auto it = cache_.find(key);
    if (it != cache_.end()) {
        lru_.splice(lru_.begin(), lru_, it->second.second);
        return it->second.first;
    }
    TTF_Font* f = font(size, bold);
    if (!f) return nullptr;
    SDL_Color col = {c.r, c.g, c.b, 0};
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
    if (a == Align::Center) x -= surf->w / 2;
    if (a == Align::Right) x -= surf->w;
    SDL_Rect dst = {static_cast<Sint16>(x), static_cast<Sint16>(y), 0, 0};
    SDL_BlitSurface(surf, nullptr, screen_, &dst);
    return surf->w;
}

int Gfx::text_width(const std::string& s, int size, bool bold) {
    int w = 0, h = 0;
    TTF_Font* f = font(size, bold);
    if (f && !s.empty()) TTF_SizeUTF8(f, s.c_str(), &w, &h);
    return w;
}

int Gfx::line_height(int size, bool bold) {
    TTF_Font* f = font(size, bold);
    return f ? TTF_FontHeight(f) : size;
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
    SDL_Rect r = {static_cast<Sint16>(x), static_cast<Sint16>(y - 2), static_cast<Uint16>(max_w),
                  static_cast<Uint16>(line_height(size, bold) + 4)};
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
        f = TTF_OpenFont((font_dir_ + "/DejaVuSansMono.ttf").c_str(), size);
        mono_fonts_[size] = f;
    }
    if (!f) return a;
    std::string chars;
    for (char ch = 32; ch < 127; ++ch) chars += ch;
    SDL_Color col = {c.r, c.g, c.b, 0};
    a.glyphs = TTF_RenderText_Blended(f, chars.c_str(), col);
    if (a.glyphs) {
        a.w = a.glyphs->w / 95;
        a.h = a.glyphs->h;
        mono_w_[size] = a.w;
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
    if (al == Align::Center) x -= total / 2;
    if (al == Align::Right) x -= total;
    for (size_t i = 0; i < s.size(); ++i) {
        unsigned char ch = static_cast<unsigned char>(s[i]);
        if (ch < 32 || ch > 126) ch = '?';
        if (ch == ' ') continue;
        SDL_Rect src = {static_cast<Sint16>((ch - 32) * a.w), 0, static_cast<Uint16>(a.w), static_cast<Uint16>(a.h)};
        SDL_Rect dst = {static_cast<Sint16>(x + static_cast<int>(i) * a.w), static_cast<Sint16>(y), 0, 0};
        SDL_BlitSurface(a.glyphs, &src, screen_, &dst);
    }
    return total;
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
#else
    (void)on;
    (void)write_file;
#endif
}

}  // namespace tp
