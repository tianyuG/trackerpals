#include "ui.h"

#include <strings.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>

#include "miniz/tp_rename.h"  // our miniz, renamed apart from libopenmpt's
#include "miniz/miniz.h"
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
const double kHoldSeconds = 0.45;
#ifdef TP_TRIMUI
const int kBlock = 2048;  // Bluetooth headsets need the longer buffer
const char* kBatteryDir = "/sys/class/power_supply/axp2202-battery";
volatile sig_atomic_t g_terminated = 0;
void on_term(int) { g_terminated = 1; }
#else
const int kBlock = 1024;
const char* kBatteryDir = "";  // no battery on a desktop
#endif

std::string clock_text() {
    time_t now = time(nullptr);
    tm lt;
    localtime_r(&now, &lt);
    char buf[16];
    strftime(buf, sizeof buf, "%H:%M", &lt);
    return buf;
}

// The battery level, red when low and green while charging. TP_BATTERY names
// another folder with `capacity` and `status`, for trying it on a desktop.
struct Battery {
    std::string text;
    Color color = theme::TEXT_DIM;
};
Battery battery() {
    const char* dir = getenv("TP_BATTERY");
    std::string base = dir ? dir : kBatteryDir;
    Battery b;
    if (base.empty()) return b;
    std::ifstream f(base + "/capacity");
    int pct;
    if (!(f >> pct) || pct < 0 || pct > 100) return b;
    b.text = std::to_string(pct) + "%";
    std::ifstream s(base + "/status");
    std::string status;
    s >> status;
    if (status == "Charging") b.color = theme::GOOD;
    else if (pct < 15) b.color = theme::DANGER;
    return b;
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
#ifndef TP_TRIMUI  // there Pad reads these, and the firmware the power button
        case SDLK_POWER: return Btn::Power;
        case SDLK_F1: return Btn::Fn1;
        case SDLK_F2: return Btn::Fn2;
        case SDLK_KP_8: return Btn::LUp;
        case SDLK_KP_2: return Btn::LDown;
        case SDLK_KP_5: return Btn::LPress;
        case SDLK_KP_4: return Btn::LLeft;
        case SDLK_KP_6: return Btn::LRight;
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
    power_.set(Power::Screen);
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
    o.loop_passes = setting_int("loop_passes", 2);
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

void App::show_search() { show_or_leave(&Screen::is_search, make_search); }
void App::show_queue() { show_or_leave(&Screen::is_queue, make_queue); }
void App::show_playlists() { show_or_leave(&Screen::is_playlists, make_playlists); }

void App::show_or_leave(bool (Screen::*is_it)() const, std::unique_ptr<Screen> (*make)(App&)) {
    while (stack_.size() > 1 && (stack_.back()->overlay() || stack_.back()->uses_gpu())) pop();
    if ((stack_.back().get()->*is_it)()) {
        pop();
        return;
    }
    for (size_t i = 0; i < stack_.size(); ++i) {
        if (!(stack_[i].get()->*is_it)()) continue;
        while (stack_.size() > i + 1) {  // back to the one already open
            graveyard_.push_back(std::move(stack_.back()));
            stack_.pop_back();
        }
        stack_.back()->on_show();
        return;
    }
    push(make(*this));
}

void App::locate(const std::string& path) {
    show_browser();
    stack_.front()->locate(path);
}

std::string App::browser_folder() {
    std::string f = db_->get_setting("last_folder");
    return f.empty() && cfg_.roots.size() == 1 ? cfg_.roots[0] : f;
}

std::string App::folder_label(const std::string& folder) {
    if (folder.empty()) return "Library";
    std::string path = basename_of(folder), out;
    for (auto& r : cfg_.roots)
        if (folder == r || folder.compare(0, r.size() + 1, r + "/") == 0) {
            path = basename_of(r) + folder.substr(r.size());
            break;
        }
    std::stringstream parts(path);
    for (std::string name; std::getline(parts, name, '/');) {
        bool zip = name.size() > 4 && strcasecmp(name.c_str() + name.size() - 4, ".zip") == 0;
        out += (out.empty() ? "" : "/") + name + (zip ? "" : kFolderMark);
    }
    return out;
}

void App::play_file(const std::string& path, int subsong, std::vector<std::string> files) {
    if (db_->is_hidden(path)) {
        menu("Unhide " + stem_of(basename_of(path)) + "?", {
            {"Unhide and play", [this, path, subsong, files] {
                 db_->set_hidden(path, false);
                 play_file(path, subsong, files);
             }},
            {"Unhide", [this, path] { set_hidden(path, false); }},
            {"Cancel", nullptr},
        });
        return;
    }
    std::string folder = path.substr(0, path.find_last_of('/'));
    if (files.empty())
        for (auto& it : list_folder(folder, *db_, static_cast<Sort>(setting_int("sort", 0))))
            if (it.kind == ItemKind::File) files.push_back(it.path);
    int left_out = 0;
    if (player_->play_from(path, subsong, folder, files, &left_out)) {
        show_now_playing();
        if (left_out) toast(left_out == 1 ? "1 file of this folder isn't in the queue" : std::to_string(left_out) + " files of this folder aren't in the queue", 3);
    } else {
        toast(player_->error(), 4);
    }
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

bool App::skip(Btn b) {
    Player& p = *player_;
    int step = b == Btn::L1 || b == Btn::L2 ? -1 : 1;
    if ((b == Btn::L2 || b == Btn::R2) && p.has_subsongs()) {
        p.select_subsong(p.current()->subsong + step);
        return true;
    }
    if (step > 0 ? p.next_song() : p.previous_song()) return true;
    if (step < 0) {
        p.seek(0);
        return true;
    }
    if (!p.shuffling()) p.stop();
    return false;
}

void App::set_hidden(const std::string& path, bool hidden) {
    if (!scanner_->index_file(path)) {
        toast("This file can't be read");
        return;
    }
    db_->set_hidden(path, hidden);
    std::string name = stem_of(basename_of(path));
    if (hidden && player_->has_current() && db_->is_hidden(player_->current()->path)) player_->next();
    stack_.back()->on_show();
    toast(hidden ? "Hidden, won't be played: " + name : "Unhidden: " + name);
}

void App::menu(const std::string& title, std::vector<MenuItem> items, MenuExtra extra) {
    push(make_menu(*this, title, std::move(items), std::move(extra)));
}

void App::confirm(const std::string& question, std::function<void()> yes) {
    menu(question, {{"Yes", std::move(yes)}, {"No", nullptr}});
}

void App::toast(const std::string& msg, double seconds) {
    toast_ = msg;
    toast_until_ = monotonic_seconds() + seconds;
}

void App::screen_off() {
    if (!screen_on_) return;
    stop_recording("");
    screen_on_ = false;
    gfx_.fill(0, 0, gfx_.w(), gfx_.h(), theme::BG);
    gfx_.present();
    gfx_.set_backlight(false);
}

void App::play_playlist(const std::string& name, const std::vector<QueueItem>& entries, size_t start) {
    size_t skipped = 0;  // hidden ones before the start, which the queue leaves out
    for (size_t i = 0; i < start && i < entries.size(); ++i) skipped += db_->is_hidden(entries[i].id);
    if (player_->play_items(player_->playlist_group(name, entries), start - skipped)) show_now_playing();
    else toast("Those files are missing or hidden");
}

void App::play_folder(const std::string& folder) {
    int left_out = 0;
    auto items = player_->folder_items(folder, &left_out);
    if (items.empty()) {
        toast(left_out ? "Still indexing this folder. Try again in a moment" : "Nothing playable in this folder");
        return;
    }
    if (player_->play_items(items)) show_now_playing();
    else toast(player_->error().empty() ? "Those files are missing or hidden" : player_->error(), 4);
    if (left_out) toast("Playing " + tunes_text(items.size(), left_out), 4);
}

std::string count_of(long n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

std::string App::tunes_text(size_t tunes, int left_out) {
    std::string s = count_of(static_cast<long>(tunes), "tune", "tunes");
    if (left_out) s += " (" + count_of(left_out, "file", "files") + " left out)";
    return s;
}

// ---- shared drawing ----------------------------------------------------

void App::draw_header(Gfx& g, const std::string& title, const std::string& right, bool keep_end,
                      const std::vector<std::pair<std::string, Color>>& badges) {
    g.fill(0, 0, g.w(), kHeaderH, theme::PANEL);
    int sw = g.text(g.w() - 10, 8, clock_text(), 16, theme::TEXT_DIM, Align::Right);
    Battery bat = battery();
    if (!bat.text.empty()) sw += g.text_width("   ", 16) + g.text(g.w() - 10 - sw - g.text_width("   ", 16), 8, bat.text, 16, bat.color, Align::Right);
    for (auto& b : badges) sw += 16 + g.text(g.w() - 26 - sw, 8, b.first, 16, b.second, Align::Right);
    int rw = 0;
    if (!right.empty()) {
        std::string r = g.ellipsize(right, 15, 330);
        rw = g.text(g.w() - 26 - sw, 9, r, 15, theme::ACCENT, Align::Right);
    }
    int room = g.w() - 40 - sw - rw - (rw ? 6 : 0);
    std::string shown = title;
    for (size_t cut = 0; keep_end && cut < title.size() && g.text_width(shown, 19, 1) > room;) {
        do ++cut; while (cut < title.size() && (static_cast<unsigned char>(title[cut]) & 0xC0) == 0x80);
        shown = "..." + title.substr(cut);
    }
    g.text_fit(10, 6, room, shown, 19, theme::TEXT, -1, true);
}

std::string App::button_sign(Gfx& g, const std::string& button) {
    static const std::map<std::string, std::pair<const char*, const char*>> kSigns = {
        // the character, and what to write when the font doesn't have it
        {"A", {"\u24B6", "A"}}, {"B", {"\u24B7", "B"}}, {"X", {"\u24CD", "X"}}, {"Y", {"\u24CE", "Y"}},
        {"HoldA", {"\U0001F150", "Hold A"}}, {"HoldB", {"\U0001F151", "Hold B"}},
        {"HoldX", {"\U0001F167", "Hold X"}}, {"HoldY", {"\U0001F168", "Hold Y"}},
        // the sticks, moved and pressed
        {"L", {"\u24C1", "L stick"}}, {"R", {"\u24C7", "R stick"}},
        {"PressL", {"\U0001F15B", "Press L"}}, {"PressR", {"\U0001F161", "Press R"}},
        // a stick moved one way or the other: up/down, left/right
        {"UDL", {"\u25B5\u24C1\u25BD", "L stick up/down"}}, {"LRL", {"\u25C1\u24C1\u25B7", "L stick left/right"}},
        {"UDR", {"\u25B5\u24C7\u25BD", "R stick up/down"}}, {"LRR", {"\u25C1\u24C7\u25B7", "R stick left/right"}},
        // the D-pad, drawn as a heavy cross (like Select's heavy dash): up/down, left/right, one way
        {"UDD", {"\u25B5\u254B\u25BD", "D-pad up/down"}}, {"LRD", {"\u25C1\u254B\u25B7", "D-pad left/right"}},
        {"LD", {"\u25C1\u254B", "D-pad left"}}, {"RD", {"\u254B\u25B7", "D-pad right"}},
    };
    auto it = kSigns.find(button);
    if (it == kSigns.end()) return button;
    // A sign of several characters needs the middle one, the stick's letter.
    std::string probe = it->second.first;
    if (probe.size() > 4 && static_cast<unsigned char>(probe[0]) == 0xE2) probe = probe.substr(3, 3);
    return g.has_character(probe) ? it->second.first : it->second.second;
}

void App::draw_hints(Gfx& g, const std::string& hints, int y) {
    if (y < 0) {
        y = g.h() - kHintsH;
        g.fill(0, y, g.w(), kHintsH, theme::PANEL);
    }
    struct Entry {
        std::vector<std::string> buttons;  // more than one: any of them does it
        std::string text;
        std::string key;  // a key written out (L2, FN2, arrows), bright like the signs
        std::string lead;  // "Hold " before a stick's sign, bright like the sign
    };
    const int size = 13, gap = 5;
    std::vector<Entry> entries;
    int width = 0;
    for (size_t i = 0; i < hints.size();) {
        size_t e = std::min(hints.find("   ", i), hints.size());
        std::string part = hints.substr(i, e - i);
        i = std::min(hints.size(), e + 3);
        if (part.empty()) continue;
        Entry entry{{}, part, "", ""};
        // "Hold PressL" (a stick held in) is one key: the word and the sign, both bright.
        std::string lead;
        if (part.compare(0, 5, "Hold ") == 0) {
            lead = "Hold ";
            part = part.substr(5);
        }
        size_t space = part.find(' ');
        if (space != std::string::npos) {
            std::stringstream names(part.substr(0, space));
            std::vector<std::string> signs;
            std::string joined;
            bool drawn = true;
            for (std::string name; std::getline(names, name, '/');) {
                signs.push_back(button_sign(g, name));
                joined += (joined.empty() ? "" : "/") + signs.back();
                drawn = drawn && is_sign(signs.back()) && signs.back() != name;
            }
            if (drawn) entry = {signs, part.substr(space + 1), "", lead};
            else entry = {{}, part.substr(space), lead + joined, ""};
        }
        width += g.text_width(entry.key, size) + g.text_width(entry.lead, size);
        for (auto& b : entry.buttons) width += g.sign_width(b, size);
        if (!entry.buttons.empty()) width += gap + static_cast<int>(entry.buttons.size() - 1) * g.text_width("/", size);
        width += g.text_width(entry.text, size);
        entries.push_back(entry);
    }
    int n = static_cast<int>(entries.size());
    int space = n > 1 ? std::max(6, std::min(20, (g.w() - 20 - width) / (n - 1))) : 0;  // a full line gets narrower gaps
    int x = 10;
    for (auto& e : entries) {
        if (!e.lead.empty()) x += g.text(x, y + 4, e.lead, size, theme::TEXT);
        for (size_t i = 0; i < e.buttons.size(); ++i) {
            if (i) x += g.text(x, y + 4, "/", size, theme::TEXT_DIM);
            x += g.sign(x, y + 4, e.buttons[i], size, theme::TEXT);
        }
        if (!e.buttons.empty()) x += gap;
        if (!e.key.empty()) x += g.text(x, y + 4, e.key, size, theme::TEXT);
        g.text_fit(x, y + 4, std::max(0, g.w() - 10 - x), e.text, size, theme::TEXT_DIM);
        x += g.text_width(e.text, size) + space;
    }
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

int App::draw_hidden(Gfx& g, int x, int y) {
    return g.text(x, y, "\u2205", 18, theme::HIDDEN, Align::Left, 1) + 6;
}

void App::draw_chip(Gfx& g, int x, int y, int w, int h, const std::string& label) {
    g.fill(x, y, w, h, theme::chip_color(label));
    std::string l = label.substr(0, 4);
    g.text(x + w / 2, y + (h - g.line_height(12, true)) / 2, l, 12, {255, 255, 255}, Align::Center, true);
}

// ---- main loop ---------------------------------------------------------

// Select or Start pressed: true when it has to wait for the release.
bool App::pair_down(Btn b) {
    bool& down = b == Btn::Select ? select_down_ : start_down_;
    bool other = b == Btn::Select ? start_down_ : select_down_;
    if (down) return true;  // a keyboard repeating the key
    if (!screen_on_) return false;
    bool combo = setting_int("screenshots", 1) || recorder_.active();
    // Start always waits for the release, so that holding it can pause.
    if (!combo && b == Btn::Select) return false;
    down = true;
    if (b == Btn::Start) start_since_ = monotonic_seconds();
    waiting_ = other && combo ? Btn::None : b;
    if (other && combo) handle(Btn::Screenshot);
    return true;
}

bool App::repeating_now_ = false;

void App::note_key(Btn b, bool down) {
    if (!down) {
        for (auto& k : keys_shown_)
            if (k.b == b && !k.released) {
                k.released = true;
                k.last_at = monotonic_seconds();
            }
        return;
    }
    if (!recorder_.active() || b == Btn::None) return;
    double now = monotonic_seconds();
    auto it = std::find_if(keys_shown_.begin(), keys_shown_.end(), [b](const KeyShown& k) { return k.b == b; });
    if (it == keys_shown_.end()) {
        keys_shown_.push_back({b, now, now, false});
    } else {
        if (it->released) it->down_at = now;
        it->last_at = now;
        it->released = false;
    }
}

void App::button_down(Btn b, bool repeat) {
    note_key(b, true);
    repeating_ = repeat;
    repeating_now_ = repeat;
    if (b == Btn::Y && !repeat) y_down_ = true;
    held_ = Btn::None;
    if ((b == Btn::Select || b == Btn::Start) && pair_down(b)) return;
    if (screen_on_ && !stack_.back()->wants_sticks()) {
        switch (b) {
            case Btn::LUp: b = Btn::Up; break;
            case Btn::LDown: b = Btn::Down; break;
            case Btn::LLeft: b = Btn::Left; break;
            case Btn::LRight: b = Btn::Right; break;
            case Btn::LPress: case Btn::RPress: return;  // not the screen: too easy to press by accident
            case Btn::RUp: case Btn::RDown: case Btn::RLeft: case Btn::RRight: return;
            default: break;
        }
    }
    if (b == Btn::Fn1 && !repeat && screen_on_) {  // FN1 is the queue, held it is Playlists
        held_ = b;
        held_since_ = monotonic_seconds();
    } else if ((b == Btn::X || b == Btn::Y || b == Btn::L2 || b == Btn::A || b == Btn::LPress || b == Btn::RPress) && !repeat && screen_on_ && stack_.back()->wants_hold(b)) {  // wait and see
        held_ = b;
        held_since_ = monotonic_seconds();
    } else {
        handle(b);
    }
}

void App::button_up(Btn b) {
    note_key(b, false);
    if (b == Btn::Select || b == Btn::Start) {
        (b == Btn::Select ? select_down_ : start_down_) = false;
        if (waiting_ == b) {
            waiting_ = Btn::None;
            handle(b);
        }
        return;
    }
    if (b == Btn::Y) y_down_ = false;
    if (b == Btn::None || b != held_) return;
    held_ = Btn::None;
    handle(b);
}

void App::handle(Btn b) {
    last_input_ = monotonic_seconds();
    if (!screen_on_) {
        if (repeating_) return;  // a held button wakes the screen or skips once
        bool shoulder = b == Btn::L1 || b == Btn::R1 || b == Btn::L2 || b == Btn::R2;
        if (shoulder && player_->has_current() && setting_int("dark_skip", 0)) {
            skip(b);
            return;
        }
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
    if (b == Btn::Screenshot) {
        if (recorder_.active() || setting_int("screenshots", 1) == 2) toggle_recording();
        else take_screenshot();
        return;
    }
    // Select and Start go to the file manager and Now Playing from anywhere.
    // Once there, they sort and pause.
    if (b == Btn::Select && stack_.size() > 1) {
        show_browser();
        return;
    }
    if (b == Btn::HoldStart) {
        if (player_->has_current()) {
            player_->toggle_pause();
            toast(player_->paused() ? "Paused" : "Playing", 1);
        }
        return;
    }
    if (b == Btn::Start && !stack_.back()->is_now_playing()) {
        show_now_playing();
        return;
    }
    if (b == Btn::Fn1) {
        show_queue();
        return;
    }
    if (b == Btn::HoldFn1) {
        show_playlists();
        return;
    }
    if (b == Btn::Fn2) {
        show_search();
        return;
    }
    stack_.back()->key(b);
}

// Starts or stops video capture into data/videos/<date>-<time>.mkv: the
// screen as it is drawn, and the music as it is heard.
void App::toggle_recording() {
    if (recorder_.active()) {
        stop_recording("");
        return;
    }
    std::string dir = cfg_.data_dir + "/videos";
    mkdir(dir.c_str(), 0755);
    struct statvfs st;
    if (statvfs(dir.c_str(), &st) == 0 && static_cast<uint64_t>(st.f_bavail) * st.f_frsize < 256ull * 1024 * 1024) {
        toast("Not enough room on the card for a video", 2);
        return;
    }
    char stamp[32];
    time_t now = time(nullptr);
    strftime(stamp, sizeof stamp, "%Y-%m-%d-%H%M%S", localtime(&now));
    std::string path = dir + "/" + stamp + ".mkv";
    for (int n = 2; access(path.c_str(), F_OK) == 0; ++n) path = dir + "/" + stamp + "-" + std::to_string(n) + ".mkv";
    std::string err;
    if (toast_.compare(0, 5, "Video") == 0) toast_.clear();  // about the one before
    if (!recorder_.start(path, gfx_.surface()->w, gfx_.surface()->h, 30, player_->sample_rate(), player_->audio_delay(), err)) {
        fprintf(stderr, "video: %s %s\n", path.c_str(), err.c_str());
        toast("Video capture could not start", 2);
        return;
    }
    player_->set_recorder(&recorder_);
    keys_shown_.clear();  // not the Select and Start that started it
    fprintf(stderr, "video: recording %s\n", path.c_str());
}

void App::stop_recording(const std::string& why) {
    if (!recorder_.active()) return;
    player_->set_recorder(nullptr);
    std::string problem = recorder_.stop();
    if (problem.empty()) problem = why;
    fprintf(stderr, "video: saved %s %s\n", recorder_.path().c_str(), problem.c_str());
    toast(problem.empty() ? "Video saved" : problem + ": video saved", 2.5);
}

// While recording, a see-through box in the bottom right corner shows the
// buttons being pressed, as signs like those in the info bar. It is drawn
// before the frame goes to the video, so the video has it too.
void App::draw_keys_pressed(Gfx& g) {
    double now = monotonic_seconds();
    auto stick = [](Btn b) { return b >= Btn::LUp && b <= Btn::RRight && b != Btn::LPress; };
    // Gone 0.6 s after it was let go; stick pushes, which may never say so, 0.6 s after the last.
    keys_shown_.erase(std::remove_if(keys_shown_.begin(), keys_shown_.end(),
                                     [&](const KeyShown& k) {
                                         return (k.released || stick(k.b)) && now - k.last_at > 0.6;
                                     }),
                      keys_shown_.end());
    if (keys_shown_.empty()) return;
    std::vector<std::string> labels;
    std::vector<bool> down;  // still held: keys held together get a + between them
    while (keys_shown_.size() > 6) keys_shown_.erase(keys_shown_.begin());
    for (const auto& k : keys_shown_) {
        bool held = !k.released && now - k.down_at > 0.5;
        std::string name;
        switch (k.b) {
            case Btn::A: name = held ? "HoldA" : "A"; break;
            case Btn::B: name = held ? "HoldB" : "B"; break;
            case Btn::X: name = held ? "HoldX" : "X"; break;
            case Btn::Y: name = held ? "HoldY" : "Y"; break;
            case Btn::Up: name = "\u2191"; break;
            case Btn::Down: name = "\u2193"; break;
            case Btn::Left: name = "\u2190"; break;
            case Btn::Right: name = "\u2192"; break;
            case Btn::L1: name = "L1"; break;
            case Btn::R1: name = "R1"; break;
            case Btn::L2: name = "L2"; break;
            case Btn::R2: name = "R2"; break;
            case Btn::Select: name = kSelectSign; break;
            case Btn::Start: name = kStartSign; break;
            case Btn::Menu: name = "MENU"; break;
            case Btn::Fn1: name = "FN1"; break;
            case Btn::Fn2: name = "FN2"; break;
            case Btn::LUp: name = "\u25B5\u24C1"; break;
            case Btn::LDown: name = "\u24C1\u25BD"; break;
            case Btn::LLeft: name = "\u25C1\u24C1"; break;
            case Btn::LRight: name = "\u24C1\u25B7"; break;
            case Btn::RUp: name = "\u25B5\u24C7"; break;
            case Btn::RDown: name = "\u24C7\u25BD"; break;
            case Btn::RLeft: name = "\u25C1\u24C7"; break;
            case Btn::RRight: name = "\u24C7\u25B7"; break;
            case Btn::LPress: name = "PressL"; break;
            case Btn::RPress: name = "PressR"; break;
            default: continue;
        }
        labels.push_back(button_sign(g, name));
        down.push_back(!k.released && !stick(k.b));
    }
    if (labels.empty()) return;
    const int size = 18;
    auto sep = [&](size_t i) { return down[i - 1] && down[i] ? std::string(" + ") : std::string("  "); };
    int w = 0;
    for (size_t i = 0; i < labels.size(); ++i)
        w += (i ? g.text_width(sep(i), size) : 0) + (is_sign(labels[i]) ? g.sign_width(labels[i], size) : g.text_width(labels[i], size));
    int bw = w + 24, bh = 32, x = g.w() - 12 - bw, y = g.h() - kHintsH - bh - 48;  // clear of Now Playing's bar
    // Light and see-through with black keys (Tianyu): stands out on the dark screens.
    const Color ink{0, 0, 0}, plus{70, 70, 70};
    g.blend(x, y, bw, bh, Color{236, 236, 240}, 200);
    int tx = x + 12, ty = y + (bh - g.line_height(size)) / 2;
    for (size_t i = 0; i < labels.size(); ++i) {
        if (i) tx += g.text(tx, ty, sep(i), size, plus);
        tx += is_sign(labels[i]) ? g.sign(tx, ty, labels[i], size, ink) : g.text(tx, ty, labels[i], size, ink);
    }
}

// A red mark and the time so far, drawn after the frame went to the video.
void App::draw_recording(Gfx& g) {
    int secs = static_cast<int>(recorder_.seconds());
    char label[32];
    snprintf(label, sizeof label, "REC %d:%02d", secs / 60, secs % 60);
    int w = g.text_width(label, 14) + 36, x = (g.w() - w) / 2, y = 6;
    g.fill(x, y, w, 26, theme::PANEL_HI);
    if (secs % 2 == 0 || recorder_.seconds() - secs < 0.5) g.fill(x + 10, y + 8, 10, 10, theme::DANGER);
    g.text(x + 28, y + 4, label, 14, theme::TEXT);
}

// Saves what is on the screen as data/screenshots/<date>-<time>.png.
void App::take_screenshot() {
    SDL_Surface* picture = nullptr;
    std::string dir = cfg_.data_dir + "/screenshots", bmp = dir + "/visualizer.bmp";
    mkdir(dir.c_str(), 0755);
    if (stack_.back()->uses_gpu()) {
        if (stack_.back()->save_picture(bmp)) picture = SDL_LoadBMP(bmp.c_str());
        unlink(bmp.c_str());
    } else {
        if (toast_.compare(0, 10, "Screenshot") == 0) toast_.clear();  // about the one before
        draw(drawn_at_);
        picture = gfx_.surface();
    }
    SDL_Surface* rgb = picture ? SDL_ConvertSurfaceFormat(picture, SDL_PIXELFORMAT_RGB24, 0) : nullptr;
    if (picture && picture != gfx_.surface()) SDL_FreeSurface(picture);
    bool ok = false;
    if (rgb) {
        std::vector<unsigned char> rows;  // without the padding SDL leaves after each row
        size_t row = static_cast<size_t>(rgb->w) * 3, size = 0;
        for (int y = 0; y < rgb->h; ++y) {
            const unsigned char* p = static_cast<const unsigned char*>(rgb->pixels) + y * rgb->pitch;
            rows.insert(rows.end(), p, p + row);
        }
        void* png = tdefl_write_image_to_png_file_in_memory_ex(rows.data(), rgb->w, rgb->h, 3, &size, 3, MZ_FALSE);
        char stamp[32];
        time_t now = time(nullptr);
        strftime(stamp, sizeof stamp, "%Y-%m-%d-%H%M%S", localtime(&now));
        std::string path = dir + "/" + stamp + ".png";
        for (int n = 2; access(path.c_str(), F_OK) == 0; ++n) path = dir + "/" + stamp + "-" + std::to_string(n) + ".png";
        FILE* f = png ? fopen(path.c_str(), "wb") : nullptr;
        if (f) {
            ok = fwrite(png, 1, size, f) == size;
            ok = fclose(f) == 0 && ok;
            if (!ok) unlink(path.c_str());
        }
        fprintf(stderr, "screenshot: %s %s\n", path.c_str(), ok ? "saved" : strerror(errno));
        mz_free(png);
        SDL_FreeSurface(rgb);
    }
    if (!rgb) fprintf(stderr, "screenshot: no picture: %s\n", SDL_GetError());
    toast(ok ? "Screenshot saved" : "Screenshot could not be saved", 1.5);
}

void App::draw(double t) {
    drawn_at_ = t;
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

// Buffers the sound card got late, in the log when there are new ones: a late
// buffer is a gap in the sound, which tells a gap apart from noise made elsewhere.
void App::log_audio_lateness() {
    double now = monotonic_seconds();
    if (now < late_logged_at_ + 5) return;
    late_logged_at_ = now;
    const AudioStats& st = player_->output().stats;
    int late = st.late;
    if (late == late_logged_) return;
    fprintf(stderr, "audio: %d late buffers so far (+%d), load %d%%, worst %d%%, %s\n", late, late - late_logged_,
            st.load_pct.load(), st.peak_load_pct.load(), bg_->busy() ? "indexing" : recorder_.active() ? "recording" : "idle");
    late_logged_ = late;
}

void App::run() {
    const int kYDown = -1, kYUp = -2, kWait = -3;
    std::vector<int> script;  // buttons by number
    {
        std::stringstream ss(cfg_.script);
        std::string k;
        const char* names[] = {"UP", "DOWN", "LEFT", "RIGHT", "A", "B", "X", "Y", "L1", "R1", "L2", "R2", "SELECT", "START", "MENU",
                               "POWER", "HOLDX", "HOLDY", "FN1", "FN2", "LUP", "LDOWN", "LLEFT", "LRIGHT", "LPRESS",
                               "RUP", "RDOWN", "RLEFT", "RRIGHT", "RPRESS", "SCREENSHOT", "HOLDL2", "HOLDA", "HOLDLPRESS", "HOLDFN1", "HOLDSTART", "HOLDRPRESS"};
        while (std::getline(ss, k, ',')) {
            // Y pressed and let go, for the buttons used while it is held.
            if (k == "YDOWN") script.push_back(kYDown);
            if (k == "YUP") script.push_back(kYUp);
            if (k == "WAIT") script.push_back(kWait);  // a pause as long as one press
            for (int i = 0; i < static_cast<int>(sizeof names / sizeof *names); ++i)
                if (k == names[i]) script.push_back(i);
        }
    }
    size_t script_pos = 0;
    int frame = 0, script_hold = 0;
    double start = monotonic_seconds();
    while (!quit_) {
        double frame_start = monotonic_seconds();
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_QUIT) quit_ = true;
            if (e.type == SDL_KEYDOWN) {
                Btn b = map_key(e.key.keysym.sym);
                if (b != Btn::None && !((b == Btn::X || b == Btn::Y || b == Btn::L2 || b == Btn::A || b == Btn::LPress || b == Btn::Fn1) && e.key.repeat)) button_down(b, e.key.repeat);
            }
            if (e.type == SDL_KEYUP) button_up(map_key(e.key.keysym.sym));
        }
#ifdef TP_TRIMUI
        pad_->poll(monotonic_seconds(), [this](Btn b) { button_down(b, pad_->repeating()); }, [this](Btn b) { button_up(b); });
        if (g_terminated) quit_ = true;
#endif
        // Start held on its own: pause or play, from any screen.
        if (waiting_ == Btn::Start && start_down_ && monotonic_seconds() - start_since_ > kHoldSeconds) {
            waiting_ = Btn::None;
            handle(Btn::HoldStart);
        }
        if (held_ != Btn::None && monotonic_seconds() - held_since_ > kHoldSeconds) {
            Btn b = held_ == Btn::X ? Btn::HoldX : held_ == Btn::Y ? Btn::HoldY : held_ == Btn::A ? Btn::HoldA
                  : held_ == Btn::LPress ? Btn::HoldPressL : held_ == Btn::RPress ? Btn::HoldPressR : held_ == Btn::Fn1 ? Btn::HoldFn1 : Btn::HoldL2;
            held_ = Btn::None;
            handle(b);
        }
        if (script_pos < script.size() && frame % 3 == 2 && !bg_->busy()) {
            int b = script[script_pos++];
            if (b == kYDown) y_down_ = true;
            else if (b == kYUp) y_down_ = false;
            else if (b == kWait) {
            } else {
                note_key(static_cast<Btn>(b), true);  // pressed and let go at once
                note_key(static_cast<Btn>(b), false);
                handle(static_cast<Btn>(b));
            }
        }
        graveyard_.clear();
        player_->update();
        log_audio_lateness();

        double now = monotonic_seconds();
        // Idle for the set time: screen off, wherever you are and whether or not
        // music plays. Not in the visualizer, nor while recording.
        int off_s = setting_int("screen_off_s", setting_int("screen_off_min", 2) * 60);  // the old setting was in minutes
        if (screen_on_ && off_s > 0 && !stack_.back()->uses_gpu() && !recorder_.active() && now - last_input_ > off_s)
            screen_off();

        bool gpu = stack_.back()->uses_gpu();
        // Full speed only for the visualizer, some for a moving picture or a
        // button press, and the firmware's own choice for music alone.
        bool moving = (stack_.back()->is_now_playing() && player_->playing()) || now - last_input_ < 3;
        power_.set(!screen_on_ ? Power::Low : gpu || recorder_.active() ? Power::Full : moving ? Power::Screen : Power::Low);
        if (recorder_.active()) {
            std::string problem = recorder_.take_problem();
            if (!problem.empty()) stop_recording(problem);
        }
        if (screen_on_ && gpu) {
            stack_.back()->render(now - start);
        } else if (screen_on_) {
            draw(now - start);
            if (recorder_.active()) {
                draw_keys_pressed(gfx_);
                SDL_Surface* s = gfx_.surface();
                recorder_.frame_xrgb(s->pixels, s->pitch, s->w, s->h);
                draw_recording(gfx_);
            }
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
        if (!screen_on_) SDL_Delay(100);
        else if (!gpu) SDL_Delay(static_cast<Uint32>(std::max(4.0, 33 - (monotonic_seconds() - frame_start) * 1000)));
    }
    db_->set_setting("last_folder", db_->get_setting("last_folder"));
}

}  // namespace tp
