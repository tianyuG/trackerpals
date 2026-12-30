#include "ui.h"

#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sstream>

#include "screens.h"
#ifdef TP_TRIMUI
#include <signal.h>

#include "pad.h"
#endif

namespace tp {

namespace {
const int kHeaderH = 34;
const int kHintsH = 24;
const int kSampleRate = 48000;
#ifdef TP_TRIMUI
const int kBlock = 2048;  // Bluetooth headsets need the longer buffer
const char* kBatteryFile = "/sys/class/power_supply/axp2202-battery/capacity";
volatile sig_atomic_t g_terminated = 0;
void on_term(int) { g_terminated = 1; }
#else
const int kBlock = 1024;
const char* kBatteryFile = "/dev/null";  // no battery on a desktop
#endif

std::string clock_text() {
    time_t now = time(nullptr);
    tm lt;
    localtime_r(&now, &lt);
    char buf[16];
    strftime(buf, sizeof buf, "%H:%M", &lt);
    return buf;
}

std::string battery_text() {
    std::ifstream f(kBatteryFile);
    int pct;
    if (f >> pct && pct >= 0 && pct <= 100) return std::to_string(pct) + "%";
    return "";
}
}  // namespace

// The keyboard stands in for the buttons on a desktop; the Brick Pro's own
// buttons come through Pad.
Btn map_key(SDL_Keycode k) {
    switch (k) {
        case SDLK_UP: return Btn::Up;
        case SDLK_DOWN: return Btn::Down;
        case SDLK_LEFT: return Btn::Left;
        case SDLK_RIGHT: return Btn::Right;
        case SDLK_SPACE: return Btn::A;
        case SDLK_LCTRL: return Btn::B;
        case SDLK_LSHIFT: return Btn::X;
        case SDLK_LALT: return Btn::Y;
        case SDLK_e: return Btn::L1;
        case SDLK_t: return Btn::R1;
        case SDLK_TAB: return Btn::L2;
        case SDLK_BACKSPACE: return Btn::R2;
        case SDLK_RCTRL: return Btn::Select;
        case SDLK_RETURN: return Btn::Start;
        case SDLK_ESCAPE: return Btn::Menu;
#ifndef TP_TRIMUI  // there the firmware handles the power button
        case SDLK_POWER: return Btn::Power;
#endif
        default: return Btn::None;
    }
}

std::string fmt_time(double s) {
    if (s <= 0) return "--:--";
    int t = static_cast<int>(s);
    char buf[16];
    snprintf(buf, sizeof buf, "%d:%02d", t / 60, t % 60);
    return buf;
}

std::string fmt_played(double ts) {
    if (ts <= 0) return "never";
    double ago = now_seconds() - ts;
    if (ago < 60) return "just now";
    if (ago < 3600) return std::to_string(static_cast<int>(ago / 60)) + " min ago";
    if (ago < 86400) return std::to_string(static_cast<int>(ago / 3600)) + " h ago";
    if (ago < 86400 * 30) return std::to_string(static_cast<int>(ago / 86400)) + " d ago";
    time_t t = static_cast<time_t>(ts);
    tm lt;
    localtime_r(&t, &lt);
    char buf[24];
    strftime(buf, sizeof buf, "%Y-%m-%d", &lt);
    return buf;
}

App::App(AppConfig cfg) : cfg_(std::move(cfg)) {}

App::~App() {
    if (!screen_on_) gfx_.set_backlight(true);
    stack_.clear();
    graveyard_.clear();
    player_.reset();
    bg_.reset();
    scanner_.reset();
    db_.reset();
    gfx_.shutdown();
}

bool App::init(std::string& err) {
    if (!gfx_.init(cfg_.font_dir, err)) return false;
    mkdir(cfg_.data_dir.c_str(), 0755);
    db_.reset(new Database(cfg_.data_dir + "/trackerpals.db"));
    if (!db_->ok()) {
        err = "database: " + db_->error();
        return false;
    }
    if (!db_->attach_archive(cfg_.data_dir + "/archive.db")) fprintf(stderr, "archive.db could not be opened\n");
    apply_engine_settings();
    scanner_.reset(new Scanner(*db_));
    std::vector<std::string> existing;
    for (auto& r : cfg_.roots) {
        struct stat st;
        if (stat(r.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) existing.push_back(r);
    }
    cfg_.roots = existing;
    bg_.reset(new BackgroundScanner(*scanner_, cfg_.roots));
    AudioOut* out = make_sdl_audio();
    player_.reset(new Player(*db_, *scanner_, out, kSampleRate, kBlock));
    if (!player_->error().empty()) toast(player_->error(), 6);
    bg_->start();
#ifdef TP_TRIMUI
    pad_.reset(new Pad());
    signal(SIGTERM, on_term);
    signal(SIGINT, on_term);
#endif
    push(make_browser(*this));
    last_input_ = monotonic_seconds();
    return true;
}

int App::setting_int(const std::string& key, int fallback) {
    std::string v = db_->get_setting(key);
    return v.empty() ? fallback : atoi(v.c_str());
}

void App::set_setting_int(const std::string& key, int value) { db_->set_setting(key, std::to_string(value)); }

void App::apply_engine_settings() {
    EngineOptions o = engine_options();
    o.sample_rate = kSampleRate;
    o.sid_engine = setting_int("sid_engine", 3);
    o.mpt_taps = setting_int("mpt_taps", 8);
    o.default_seconds = setting_int("default_seconds", 180);
    engines_init(o);
}

// ---- screens -----------------------------------------------------------

void App::push(std::unique_ptr<Screen> s) {
    stack_.push_back(std::move(s));
    stack_.back()->on_show();
}

void App::pop() {
    if (stack_.size() <= 1) return;
    graveyard_.push_back(std::move(stack_.back()));
    stack_.pop_back();
    stack_.back()->on_show();
}

void App::replace_top(std::unique_ptr<Screen> s) {
    graveyard_.push_back(std::move(stack_.back()));
    stack_.pop_back();
    push(std::move(s));
}

void App::show_browser() {
    while (stack_.size() > 1) {
        graveyard_.push_back(std::move(stack_.back()));
        stack_.pop_back();
    }
    stack_.back()->on_show();
}

void App::show_now_playing() {
    while (stack_.size() > 1 && (stack_.back()->overlay() || stack_.back()->uses_gpu())) pop();
    if (stack_.back()->is_now_playing()) return;
    // Keep a single Now Playing: drop an older one further down the stack.
    for (size_t i = 0; i < stack_.size(); ++i) {
        if (stack_[i]->is_now_playing()) {
            graveyard_.push_back(std::move(stack_[i]));
            stack_.erase(stack_.begin() + static_cast<long>(i));
            break;
        }
    }
    push(make_now_playing(*this));
}

void App::menu(const std::string& title, std::vector<MenuItem> items) { push(make_menu(*this, title, std::move(items))); }

void App::confirm(const std::string& question, std::function<void()> yes) {
    menu(question, {{"Yes", std::move(yes)}, {"No", nullptr}});
}

void App::toast(const std::string& msg, double seconds) {
    toast_ = msg;
    toast_until_ = monotonic_seconds() + seconds;
}

void App::screen_off() {
    if (!screen_on_) return;
    screen_on_ = false;
    gfx_.fill(0, 0, gfx_.w(), gfx_.h(), theme::BG);
    gfx_.present();
    gfx_.set_backlight(false);
}

void App::play_ids(const std::vector<long>& ids, size_t start) {
    if (start >= ids.size()) return;
    std::vector<QueueItem> items;
    for (size_t i = start; i < ids.size(); ++i) {
        QueueItem item;
        item.id = ids[i];
        items.push_back(item);
    }
    if (player_->play_items(items)) show_now_playing();
    else toast("Those files are missing");
}

void App::play_folder(const std::string& folder) {
    int left_out = 0;
    auto items = player_->folder_items(folder, &left_out);
    if (items.empty()) {
        toast(left_out ? "Still indexing this folder. Try again in a moment" : "Nothing playable in this folder");
        return;
    }
    if (player_->play_items(items)) show_now_playing();
    else toast(player_->error().empty() ? "Those files are missing" : player_->error(), 4);
    if (left_out) toast("Playing " + tunes_text(items.size(), left_out), 4);
}

std::string App::tunes_text(size_t tunes, int left_out) {
    std::string s = std::to_string(tunes) + (tunes == 1 ? " tune" : " tunes");
    if (left_out) s += " (" + std::to_string(left_out) + " files left out)";
    return s;
}

// ---- shared drawing ----------------------------------------------------

void App::draw_header(Gfx& g, const std::string& title, const std::string& right, bool select_icon) {
    g.fill(0, 0, g.w(), kHeaderH, theme::PANEL);
    std::string status = clock_text();
    std::string bat = battery_text();
    if (!bat.empty()) status = bat + "   " + status;
    int sw = g.text(g.w() - 10, 8, status, 16, theme::TEXT_DIM, Align::Right);
    int rw = 0;
    if (!right.empty()) {
        std::string r = g.ellipsize(right, 15, 220);
        rw = g.text(g.w() - 26 - sw, 9, r, 15, theme::ACCENT, Align::Right);
        if (select_icon) {  // U+1CD23, as printed on the button
            const int s = 5, x = g.w() - 26 - sw - rw - 2 * s - 7, y = 13;
            g.fill(x, y, 2 * s, s, theme::ACCENT);
            g.fill(x + s, y + s, s, s, theme::ACCENT);
            rw += 2 * s + 7;
        }
    }
    g.text_fit(10, 6, g.w() - 40 - sw - rw, title, 19, theme::TEXT, -1, true);
}

void App::draw_hints(Gfx& g, const std::string& hints) {
    int y = g.h() - kHintsH;
    g.fill(0, y, g.w(), kHintsH, theme::PANEL);
    std::string line = hints;
    if (g.text_width(line, 13) > g.w() - 20)  // a long line gets narrower gaps
        for (size_t i = 0; (i = line.find("   ", i)) != std::string::npos; i += 2) line.erase(i, 1);
    if (!line.empty()) g.text_fit(10, y + 4, g.w() - 20, line, 13, theme::TEXT_DIM);
}

void App::draw_mini_player(Gfx& g, int y, double t) {
    const NowPlaying* now = player_->current();
    if (!now) return;
    int h = 38;
    g.fill(0, y, g.w(), h, theme::PANEL_HI);
    double pos = player_->position();
    if (now->song->duration > 0)
        g.fill(0, y, static_cast<int>(g.w() * std::min(1.0, pos / now->song->duration)), 2, theme::ACCENT);
    if (player_->paused()) {
        g.fill(12, y + 11, 5, 16, theme::ACCENT);
        g.fill(21, y + 11, 5, 16, theme::ACCENT);
    } else {
        g.triangle(12, y + 10, 12, y + 27, 27, y + 18, theme::GOOD);
    }
    std::string tm = fmt_time(pos) + " / " + fmt_time(now->song->duration);
    int tw = g.text(g.w() - 10, y + 10, tm, 15, theme::TEXT_DIM, Align::Right);
    g.text_fit(40, y + 9, g.w() - 60 - tw, now->song->title, 17, theme::TEXT, t);
}

void App::draw_stars(Gfx& g, int x, int y, int rating, int size) {
    // The star is small in a half-width font: draw it larger, in the same place.
    int big = size * 9 / 5, top = y + (58 * size - 62 * big) / 100;
    for (int i = 0; i < 5; ++i)
        g.text(x + i * (size + 1) + size / 2, top, "\xe2\x98\x85", big, i < rating ? theme::STAR : theme::STAR_OFF, Align::Center);
}

void App::draw_chip(Gfx& g, int x, int y, int w, int h, const std::string& label) {
    g.fill(x, y, w, h, theme::chip_color(label));
    std::string l = label.substr(0, 4);
    g.text(x + w / 2, y + (h - g.line_height(12, true)) / 2, l, 12, {255, 255, 255}, Align::Center, true);
}

// ---- main loop ---------------------------------------------------------

void App::handle(Btn b) {
    last_input_ = monotonic_seconds();
    if (!screen_on_) {
        screen_on_ = true;
        gfx_.set_backlight(true);
        return;  // the press that wakes the screen does nothing else
    }
    if (b == Btn::Menu) {
        if (stack_.back()->overlay()) pop();
        else confirm("Quit TrackerPals? The music stops.", [this] { quit(); });
        return;
    }
    if (b == Btn::Power) {
        screen_off();
        return;
    }
    // Select and Start go to the file manager and Now Playing from anywhere.
    // Once there, they sort and pause.
    if (b == Btn::Select && stack_.size() > 1) {
        show_browser();
        return;
    }
    if (b == Btn::Start && !stack_.back()->is_now_playing()) {
        show_now_playing();
        return;
    }
    stack_.back()->key(b);
}

void App::draw(double t) {
    Gfx& g = gfx_;
    // Draw the topmost full screen, then any overlays above it.
    size_t base = stack_.size() - 1;
    while (base > 0 && stack_[base]->overlay()) --base;
    for (size_t i = base; i < stack_.size(); ++i) {
        if (i == base) g.fill(0, 0, g.w(), g.h(), theme::BG);
        stack_[i]->draw(g, t);
    }
    draw_hints(g, stack_.back()->hints());
    if (!toast_.empty() && monotonic_seconds() < toast_until_) {
        int w = std::min(g.w() - 40, g.text_width(toast_, 16) + 30);
        int x = (g.w() - w) / 2, y = g.h() - kHintsH - 90;
        g.fill(x, y, w, 34, theme::PANEL_HI);
        g.fill(x, y, 3, 34, theme::ACCENT);
        g.text_fit(x + 15, y + 8, w - 25, toast_, 16, theme::TEXT);
    }
}

void App::run() {
    std::vector<Btn> script;
    {
        std::stringstream ss(cfg_.script);
        std::string k;
        const char* names[] = {"UP", "DOWN", "LEFT", "RIGHT", "A", "B", "X", "Y", "L1", "R1", "L2", "R2", "SELECT", "START", "MENU"};
        while (std::getline(ss, k, ','))
            for (int i = 0; i < 15; ++i)
                if (k == names[i]) script.push_back(static_cast<Btn>(i));
    }
    size_t script_pos = 0;
    int frame = 0, script_hold = 0;
    double start = monotonic_seconds();
    while (!quit_) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_QUIT) quit_ = true;
            if (e.type == SDL_KEYDOWN) {
                Btn b = map_key(e.key.keysym.sym);
                if (b != Btn::None) handle(b);
            }
        }
#ifdef TP_TRIMUI
        pad_->poll(monotonic_seconds(), [this](Btn b) { handle(b); });
        if (g_terminated) quit_ = true;
#endif
        if (script_pos < script.size() && frame % 3 == 2 && !bg_->busy()) handle(script[script_pos++]);
        graveyard_.clear();
        player_->update();

        double now = monotonic_seconds();
        int off_min = setting_int("screen_off_min", 2);
        if (screen_on_ && off_min > 0 && player_->playing() && !stack_.back()->uses_gpu() &&
            now - last_input_ > off_min * 60.0)
            screen_off();

        bool gpu = stack_.back()->uses_gpu();
        if (screen_on_ && gpu) {
            stack_.back()->render(now - start);
        } else if (screen_on_) {
            draw(now - start);
            gfx_.present();
        }
        ++frame;
        if (!cfg_.screenshot.empty() && bg_->busy()) script_hold = frame;  // let indexing finish first
        if (!cfg_.screenshot.empty() && script_pos >= script.size() &&
            frame > script_hold + static_cast<int>(script.size()) * 3 + 8 + cfg_.extra_frames) {
            if (!gpu || !stack_.back()->save_picture(cfg_.screenshot)) gfx_.save_bmp(cfg_.screenshot.c_str());
            quit_ = true;
        }
        // ~30 fps while something moves on screen, much less when the screen is
        // off. The visualizer paces itself.
        if (!screen_on_ || !gpu) SDL_Delay(screen_on_ ? 33 : 100);
    }
    db_->set_setting("last_folder", db_->get_setting("last_folder"));
}

}  // namespace tp
