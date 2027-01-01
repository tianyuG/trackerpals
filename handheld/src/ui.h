// The button-driven UI for the handhelds: library browser, Now Playing,
// queue, playlists and settings. The Pi build's touch UI, redone for a D-pad.
#pragma once

#include <functional>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "db.h"
#include "gfx.h"
#include "library.h"
#include "player.h"
#include "power.h"
#include "recorder.h"

namespace tp {

enum class Btn {
    Up, Down, Left, Right, A, B, X, Y, L1, R1, L2, R2, Select, Start, Menu, Power, HoldX, HoldY, Fn1, Fn2,
    // The sticks. A screen gets these only when it wants_sticks(). Otherwise the
    // left one is the D-pad and pressing either turns the screen off.
    LUp, LDown, LLeft, LRight, LPress, RUp, RDown, RLeft, RRight, RPress,
    Screenshot,  // Select and Start together
    HoldL2,
    HoldA,  // A held: so far only on the name keyboard's shift key
    HoldPressL,  // the left stick held in
    HoldFn1,     // FN1 held: Playlists
    HoldStart,   // Start held alone: pause or play, anywhere
    HoldPressR,  // the right stick held in
    None
};
Btn map_key(SDL_Keycode k);

// After folder names, only on the screen, as people named folders on the classic Mac OS.
const char* const kFolderMark = " \u0192";
// As printed on the two buttons.
const char* const kSelectSign = "\u2501";
const char* const kStartSign = "\u25B6";

class App;
class Pad;

class Screen {
public:
    explicit Screen(App& app) : app(app) {}
    virtual ~Screen() = default;
    virtual void on_show() {}
    virtual void key(Btn b) = 0;
    virtual void draw(Gfx& g, double t) = 0;
    virtual std::string hints() { return ""; }
    virtual bool overlay() const { return false; }  // drawn over the screen below
    // X, Y, L2 or A held down is a button of its own: HoldX, HoldY, HoldL2, HoldA.
    virtual bool wants_hold(Btn b) const { (void)b; return false; }
    virtual bool wants_sticks() const { return false; }
    virtual bool is_search() const { return false; }
    virtual void locate(const std::string& path) { (void)path; }  // the file manager: highlight this file
    virtual bool animated() const { return false; } // wants a redraw every frame
    virtual bool is_now_playing() const { return false; }
    virtual bool is_queue() const { return false; }
    virtual bool is_playlists() const { return false; }
    // Full-screen graphics: called instead of draw() while nothing is above it.
    virtual bool uses_gpu() const { return false; }
    virtual void render(double t) { (void)t; }
    virtual bool save_picture(const std::string& bmp) { (void)bmp; return false; }
    App& app;
};

struct MenuItem {
    std::string label;
    std::function<void()> action;
    std::string button = "";  // the button that does the same, as in the hints: "HoldX"
    // A setting: shown as "◀ value ▶" where the button goes. Left/Right step it
    // and A moves on to the next value; the menu stays open.
    std::function<std::string()> value = nullptr;
    std::function<void(int)> change = nullptr;
    Btn key = Btn::None;  // pressed while the menu is open, runs this entry
};

// A menu that the stick opened can tell what pushing it that way again does.
struct MenuExtra {
    std::string notice;            // a line under the items
    Btn again = Btn::None;         // this stick direction runs the highlighted entry; the other closes
};

struct AppConfig {
    std::vector<std::string> roots;
    std::string data_dir;   // database lives here
    std::string font_dir;
    std::string shader_dir;  // the visualizer effects that come with the app
    std::string screenshot; // desktop: save a BMP after a few frames, then quit
    std::string script;     // desktop: buttons to press first, e.g. "A,START"
    int extra_frames = 0;   // desktop: frames to wait after the script before the screenshot
};

class App {
public:
    explicit App(AppConfig cfg);
    ~App();
    bool init(std::string& err);
    void run();

    // screens
    void push(std::unique_ptr<Screen> s);
    void pop();
    void replace_top(std::unique_ptr<Screen> s);
    void show_now_playing();
    void show_browser();  // the file manager, at the bottom of the stack
    // These two leave the screen when it is already the one open.
    void show_search();
    void show_playlists();
    void show_queue();
    void locate(const std::string& path);  // in the file manager
    // Plays a file (subsong -1) or one subsong, and queues the rest of its
    // folder. `files` is the folder as listed; empty = list it now.
    void play_file(const std::string& path, int subsong, std::vector<std::string> files = {});
    std::string browser_folder();  // the folder open in the file manager, "" = all roots
    std::string folder_label(const std::string& folder);  // "Music \u0192/amiga \u0192"
    // Marks a file as hidden or not. Hiding what is playing moves on to the next tune.
    void set_hidden(const std::string& path, bool hidden);
    void menu(const std::string& title, std::vector<MenuItem> items, MenuExtra extra = MenuExtra());
    void confirm(const std::string& question, std::function<void()> yes);
    void toast(const std::string& msg, double seconds = 2.5);
    void quit() { quit_ = true; }
    void screen_off();
    // L1/R1: the previous or next song. L2/R2: the subsong, or the song when the
    // tune has no subsongs. False at the end of the queue.
    bool skip(Btn b);
    bool repeating() const { return repeating_; }  // the button is being held, not newly pressed
    bool y_down() const { return y_down_; }  // Y is pressed at this moment
    // The button held is used with another one, so it does nothing of its own.
    void cancel_hold() { held_ = Btn::None; }
    // The button now is a repeat of one held down.
    static bool key_repeating() { return repeating_now_; }

    // shared drawing
    // `badges` go left of the battery, the first one nearest to it.
    void draw_header(Gfx& g, const std::string& title, const std::string& right = "",
                     bool keep_end = false,  // a long title loses its start, not its end
                     const std::vector<std::pair<std::string, Color>>& badges = {});
    // `hints` is "A Open   Y Menu   HoldY Next": three spaces between entries.
    // A, B, X and Y are drawn as the round buttons, filled when held.
    void draw_hints(Gfx& g, const std::string& hints, int y = -1);
    // How a button is written: "Y" is a circled Y, "HoldY" a filled one, others stay as they are.
    static std::string button_sign(Gfx& g, const std::string& button);
    static bool is_sign(const std::string& s) { return !s.empty() && (s[0] & 0x80); }
    void draw_mini_player(Gfx& g, int y, double t);
    void draw_stars(Gfx& g, int x, int y, int rating, int size);
    // The sign in front of a hidden file's name. Returns the width it takes.
    int draw_hidden(Gfx& g, int x, int y);
    void draw_chip(Gfx& g, int x, int y, int w, int h, const std::string& label);

    // puts a playlist into the queue as one group and plays it from `start`
    void play_playlist(const std::string& name, const std::vector<QueueItem>& entries, size_t start = 0);
    // the same for everything in a folder or zip
    void play_folder(const std::string& folder);
    // "12 tunes", with a note when some files had to be left out
    static std::string tunes_text(size_t tunes, int left_out);

    const std::vector<std::string>& roots() const { return cfg_.roots; }
    const std::string& data_dir() const { return cfg_.data_dir; }
    const std::string& shader_dir() const { return cfg_.shader_dir; }
    Database& db() { return *db_; }
    Scanner& scanner() { return *scanner_; }
    BackgroundScanner& bg() { return *bg_; }
    Player& player() { return *player_; }
    Recorder& recorder() { return recorder_; }
    Gfx& gfx() { return gfx_; }
    PowerControl& power() { return power_; }

    // settings, stored in the database
    int setting_int(const std::string& key, int fallback);
    void set_setting_int(const std::string& key, int value);
    void apply_engine_settings();

private:
    void show_or_leave(bool (Screen::*is_it)() const, std::unique_ptr<Screen> (*make)(App&));
    void handle(Btn b);
    void button_down(Btn b, bool repeat = false);
    void button_up(Btn b);
    bool pair_down(Btn b);
    void take_screenshot();
    void toggle_recording();
    void stop_recording(const std::string& why);
    void draw_recording(Gfx& g);
    void draw_keys_pressed(Gfx& g);
    void log_audio_lateness();
    double late_logged_at_ = 0;
    int late_logged_ = 0;
    void note_key(Btn b, bool down);
    // While recording: the buttons pressed lately, for the overlay.
    struct KeyShown {
        Btn b;
        double down_at, last_at;
        bool released;
    };
    std::vector<KeyShown> keys_shown_;
    void draw(double t);

    AppConfig cfg_;
    Gfx gfx_;
    PowerControl power_;
    Recorder recorder_;  // before the player, so it outlives the sound it is given
    std::unique_ptr<Database> db_;
    std::unique_ptr<Scanner> scanner_;
    std::unique_ptr<BackgroundScanner> bg_;
    std::unique_ptr<Player> player_;
#ifdef TP_TRIMUI
    std::unique_ptr<Pad> pad_;
#endif
    std::vector<std::unique_ptr<Screen>> stack_;
    std::vector<std::unique_ptr<Screen>> graveyard_;  // popped screens, freed after the event
    std::string toast_;
    double toast_until_ = 0;
    bool quit_ = false;
    bool screen_on_ = true;
    double last_input_ = 0;
    double drawn_at_ = 0;  // the time given to the last draw()
    double held_since_ = 0;  // since when X or Y is held, while it may still become HoldX or HoldY
    Btn held_ = Btn::None;
    static bool repeating_now_;
    bool repeating_ = false;
    bool y_down_ = false;
    // Select and Start act when released, so that pressing both does neither's job.
    bool select_down_ = false, start_down_ = false;
    double start_since_ = 0;
    Btn waiting_ = Btn::None;  // the one that acts on release
};

std::string fmt_time(double seconds);
std::string fmt_played(double ts);
// "1 tune", "2 tunes": a count with the word that agrees with it.
std::string count_of(long n, const char* one, const char* many);

}  // namespace tp
