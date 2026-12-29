// Drawing for the handheld UI: SDL surfaces, SDL_ttf text with a cache, a
// monospace glyph atlas for pattern data, and a few shapes. SDL 1.2 on the
// Miyoo, SDL2 (TP_SDL2) on the TrimUI Brick Pro.
//
// Every coordinate and font size here is in a 640x480 layout. On a bigger
// screen the shapes and fonts are drawn at the panel's own resolution, so
// text stays sharp.
#pragma once

#ifdef TP_SDL2
#include <SDL2/SDL.h>
#include <SDL2/SDL_ttf.h>
using SDLKey = SDL_Keycode;
#else
#include <SDL/SDL.h>
#include <SDL/SDL_ttf.h>
#endif

#include <cmath>

#include <list>
#include <map>
#include <string>
#include <tuple>
#include <unordered_map>

namespace tp {

struct Color {
    Uint8 r, g, b;
};

namespace theme {
const Color BG{16, 18, 24}, PANEL{28, 32, 42}, PANEL_HI{40, 46, 60}, ROW_ALT{21, 24, 32};
const Color TEXT{232, 236, 244}, TEXT_DIM{140, 148, 166}, ACCENT{255, 176, 64}, ACCENT_DIM{130, 90, 34};
const Color GOOD{96, 206, 140}, DANGER{232, 96, 96}, STAR{255, 200, 64}, STAR_OFF{70, 76, 92};
const Color METER{64, 156, 255}, METER_HOT{255, 120, 80}, CURRENT_ROW{52, 44, 28}, SELECTED{44, 56, 86};
Color chip_color(const std::string& label);
}  // namespace theme

// Brick Pro: sets the brightness (1-255) and forgets the crash-recovery file.
void restore_backlight(int level);

enum class Align { Left, Center, Right };

class Gfx {
public:
    bool init(const std::string& font_dir, std::string& err);
    void shutdown();
    int w() const { return 640; }
    int h() const { return 480; }
    SDL_Surface* surface() { return screen_; }
    void present();
    bool save_bmp(const char* path) { return SDL_SaveBMP(screen_, path) == 0; }

    void fill(int x, int y, int w, int h, Color c);
    void blend(int x, int y, int w, int h, Color c, int alpha);  // 0..255
    void hline(int x, int y, int w, Color c) { fill(x, y, w, 1, c); }
    void vline(int x, int y, int h, Color c) { fill(x, y, 1, h, c); }
    void line(int x0, int y0, int x1, int y1, Color c, int thick = 1);
    void triangle(int x0, int y0, int x1, int y1, int x2, int y2, Color c);
    void clip(int x, int y, int w, int h);
    void unclip();

    // Proportional text (DejaVu Sans). Returns the width drawn.
    int text(int x, int y, const std::string& s, int size, Color c, Align a = Align::Left, bool bold = false);
    int text_width(const std::string& s, int size, bool bold = false);
    int line_height(int size, bool bold = false);
    // Text clipped to max_w; scrolls sideways when `scroll_t` >= 0 and it doesn't fit.
    void text_fit(int x, int y, int max_w, const std::string& s, int size, Color c, double scroll_t = -1, bool bold = false);
    std::string ellipsize(const std::string& s, int size, int max_w, bool bold = false);

    // Monospace text from a glyph atlas (fast for pattern data). ASCII only.
    int mono(int x, int y, const std::string& s, int size, Color c, Align a = Align::Left);
    int mono_width(int size) const;
    // Monospace text in any script, through the text cache: for artists' notes.
    void mono_text(int x, int y, const std::string& s, int size, Color c);
    int mono_columns(int size, int w);  // how many characters fit in a width

    // The screen backlight, for screen-off while music plays.
    void set_backlight(bool on);

private:
    TTF_Font* font(int size, int face);  // 0 regular, 1 bold, 2 monospace
    // Layout units to screen pixels, and back (rounded up).
    int px(double v) const { return static_cast<int>(std::floor(v * scale_)); }
    int units(int pixels) const { return static_cast<int>(std::ceil(pixels / scale_)); }
    int font_px(int size) const { return static_cast<int>(size * scale_ + 0.5); }
    void fill_px(int x, int y, int w, int h, Color c);
    SDL_Surface* rendered(const std::string& s, int size, Color c, int face);
    struct Atlas {
        SDL_Surface* glyphs = nullptr;  // 95 printable ASCII chars in a row
        int w = 0, h = 0;
    };
    Atlas& atlas(int size, Color c);

#ifdef TP_SDL2
    SDL_Window* window_ = nullptr;
    SDL_Renderer* renderer_ = nullptr;
    SDL_Texture* texture_ = nullptr;
#else
    SDL_Surface* video_ = nullptr;
#endif
    double scale_ = 1.0;
    int backlight_level_ = 128;  // of 255; read from the device before it is turned off
    SDL_Surface* screen_ = nullptr;
    std::string font_dir_;
    std::map<std::pair<int, int>, TTF_Font*> fonts_;
    std::map<int, TTF_Font*> mono_fonts_;
    std::map<std::tuple<int, Uint8, Uint8, Uint8>, Atlas> atlases_;
    std::map<int, int> mono_w_;

    using Key = std::string;
    std::list<Key> lru_;
    std::unordered_map<Key, std::pair<SDL_Surface*, std::list<Key>::iterator>> cache_;
};

}  // namespace tp
