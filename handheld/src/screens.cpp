#include "screens.h"
#include "vfs.h"

#include <sys/stat.h>

#include <strings.h>

#include <algorithm>
#include <cmath>
#include <map>

namespace tp {

namespace {

const char* const kMusicHint = "Put music in the Music folder on the SD card";
const std::vector<std::string> kSidNames = {"reSIDfp (most accurate, heaviest)", "reSIDfp fast", "reSID", "reSID fast (lightest)"};
const int kScreenH = 480;
const int kHeaderH = 34;
const int kHintsH = 24;
const int kMiniH = 38;
const int kChipW = 40;  // the coloured file format label
const int kRowH = 36;


// A scrolling list with a selection, shared by most screens.
struct ListView {
    int sel = 0;
    int top = 0;

    void clamp(int n, int rows) {
        if (n <= 0) {
            sel = top = 0;
            return;
        }
        sel = std::max(0, std::min(sel, n - 1));
        if (sel < top) top = sel;
        if (sel >= top + rows) top = sel - rows + 1;
        top = std::max(0, std::min(top, std::max(0, n - rows)));
    }

    // Up/Down move (wrapping), L1/R1 page. Returns true if it used the button.
    bool key(Btn b, int n, int rows) {
        if (n <= 0) return false;
        if (b == Btn::Up) sel = (sel + n - 1) % n;
        else if (b == Btn::Down) sel = (sel + 1) % n;
        else if (b == Btn::L1) sel = std::max(0, sel - rows);
        else if (b == Btn::R1) sel = std::min(n - 1, sel + rows);
        else return false;
        clamp(n, rows);
        return true;
    }

    void draw_scrollbar(Gfx& g, int y, int h, int n, int rows) {
        if (n <= rows) return;
        int bar_h = std::max(16, h * rows / n);
        int bar_y = y + (h - bar_h) * top / std::max(1, n - rows);
        g.fill(g.w() - 5, bar_y, 3, bar_h, theme::ACCENT);
    }
};

// Compared with the format label, so Amiga-style names ("mod.title") stay whole.
std::string without_extension(const std::string& name, const std::string& label) {
    size_t dot = name.rfind('.');
    bool ext = dot != std::string::npos && dot > 0 && strcasecmp(name.c_str() + dot + 1, label.c_str()) == 0;
    return ext ? name.substr(0, dot) : name;
}

void draw_folder_icon(Gfx& g, int x, int y, Color c) {
    g.fill(x, y + 3, 10, 4, c);
    g.fill(x, y + 6, 24, 15, c);
}

void draw_list_icon(Gfx& g, int x, int y, Color c) {
    for (int i = 0; i < 3; ++i) {
        g.fill(x, y + 4 + i * 7, 4, 3, c);
        g.fill(x + 7, y + 4 + i * 7, 17, 3, c);
    }
}

void draw_empty(Gfx& g, int y, const std::string& msg) {
    g.text(g.w() / 2, y + 60, msg, 18, theme::TEXT_DIM, Align::Center);
}

// ---- popup menu --------------------------------------------------------

class MenuScreen : public Screen {
public:
    MenuScreen(App& app, std::string title, std::vector<MenuItem> items)
        : Screen(app), title_(std::move(title)), items_(std::move(items)) {}

    bool overlay() const override { return true; }
    bool animated() const override { return true; }  // a long title scrolls

    void key(Btn b) override {
        int n = static_cast<int>(items_.size());
        if (list_.key(b, n, n)) return;
        if (b == Btn::B || b == Btn::Y || b == Btn::Menu) {
            app.pop();
        } else if (b == Btn::A && n) {
            auto action = items_[list_.sel].action;
            app.pop();  // the action may push a screen of its own
            if (action) action();
        }
    }

    void draw(Gfx& g, double t) override {
        if (shown_ < 0) shown_ = t;
        g.blend(0, 0, g.w(), g.h(), theme::BG, 150);
        int n = static_cast<int>(items_.size());
        int w = 360, row = std::min(36, (g.h() - 70) / std::max(1, n));  // long menus get tighter rows
        int h = 48 + n * row + 12;
        int x = (g.w() - w) / 2, y = std::max(10, (g.h() - h) / 2);
        g.fill(x, y, w, h, theme::PANEL);
        g.fill(x, y, w, 2, theme::ACCENT);
        g.text_fit(x + 16, y + 12, w - 32, title_, 18, theme::ACCENT, t - shown_, 1);
        for (int i = 0; i < n; ++i) {
            int ry = y + 48 + i * row;
            if (i == list_.sel) g.fill(x + 6, ry, w - 12, row - 2, theme::SELECTED);
            int room = w - 36;
            if (!items_[i].button.empty()) {
                std::string sign = App::button_sign(g, items_[i].button);
                int sx = x + w - 18, sy = ry + (row - 22) / 2;
                room -= 12 + (App::is_sign(sign) ? g.sign(sx, sy, sign, 18, theme::TEXT_DIM, Align::Right)
                                                 : g.text(sx, sy, sign, 18, theme::TEXT_DIM, Align::Right));
            }
            g.text_fit(x + 18, ry + (row - 22) / 2, room, items_[i].label, 18, i == list_.sel ? theme::TEXT : theme::TEXT_DIM);
        }
    }

    std::string hints() override { return "A Choose   B Close"; }

private:
    std::string title_;
    std::vector<MenuItem> items_;
    ListView list_;
    double shown_ = -1;
};

// ---- library browser ---------------------------------------------------

class BrowserScreen : public Screen {
public:
    explicit BrowserScreen(App& app) : Screen(app) {
        sort_ = static_cast<Sort>(app.setting_int("sort", 0));
        set_show(static_cast<Show>(app.setting_int("show", static_cast<int>(Show::Chip))));
        folder_ = app.db().get_setting("last_folder");
        if (!folder_.empty() && !inside_root(folder_)) folder_.clear();
        if (folder_.empty() && app.roots().size() == 1) folder_ = app.roots()[0];
        app.db().set_setting("last_folder", folder_);
        refresh();
        int saved = app.setting_int("last_sel", 0);
        list_.sel = saved;
        list_.clamp(static_cast<int>(items_.size()), rows());
    }

    bool animated() const override { return true; }

    void on_show() override { refresh(); }

    bool wants_hold(Btn b) const override {
        return b == Btn::X && list_.sel < static_cast<int>(items_.size()) && !is_folder(items_[static_cast<size_t>(list_.sel)]);
    }

    int rows() const {
        int h = kScreenH - kHeaderH - kHintsH - (app.player().has_current() ? kMiniH : 0);
        return h / kRowH;
    }

    bool inside_root(const std::string& f) const {
        for (auto& r : app.roots())
            if (f == r || f.compare(0, r.size() + 1, r + "/") == 0) return true;
        return false;
    }

    std::string root_of(const std::string& f) const {
        for (auto& r : app.roots())
            if (f == r || f.compare(0, r.size() + 1, r + "/") == 0) return r;
        return "";
    }

    void refresh() {
        std::pair<std::string, int> keep;
        bool had = list_.sel < static_cast<int>(items_.size());
        if (had) keep = items_[list_.sel].key();
        std::vector<Item> base = folder_.empty() ? list_roots(app.roots()) : list_folder(folder_, app.db(), sort_);
        items_.clear();
        for (auto& it : base) {
            items_.push_back(it);
            if (it.kind == ItemKind::File && expanded_.count(it.path)) {
                items_.back().expanded = true;
                for (auto& s : subsong_items(it, app.db())) items_.push_back(s);
            }
        }
        if (had) {
            for (size_t i = 0; i < items_.size(); ++i)
                if (items_[i].key() == keep) list_.sel = static_cast<int>(i);
        }
        list_.clamp(static_cast<int>(items_.size()), rows());
        scroll_start_ = -1;
    }

    void open_folder(const std::string& f) {
        sel_memory_[folder_] = list_.sel;
        folder_ = f;
        expanded_.clear();
        list_.sel = sel_memory_.count(f) ? sel_memory_[f] : 0;
        list_.top = 0;
        refresh();
        app.db().set_setting("last_folder", folder_);
    }

    void locate(const std::string& path) override {
        if (!inside_root(path) || !vfs_exists(path)) {
            app.toast("That file isn't in the library");
            return;
        }
        selecting_ = false;
        ticked_.clear();
        if (!is_listed(path)) {  // hidden by the filter
            set_show(Show::All);
            app.set_setting_int("show", static_cast<int>(Show::All));
            app.toast(std::string("Filter: ") + show_label(Show::All), 1.5);
        }
        std::string folder = path.substr(0, path.find_last_of('/'));
        if (folder != folder_) open_folder(folder);
        for (size_t i = 0; i < items_.size(); ++i)
            if (items_[i].path == path && items_[i].kind == ItemKind::File) list_.sel = static_cast<int>(i);
        list_.clamp(static_cast<int>(items_.size()), rows());
        scroll_start_ = -1;
        remember();
    }

    void go_up() {
        if (folder_.empty()) return;
        std::string root = root_of(folder_);
        std::string parent;
        if (folder_ == root) {
            if (app.roots().size() == 1) return;
            parent = "";
        } else {
            parent = folder_.substr(0, folder_.find_last_of('/'));
        }
        std::string came_from = folder_;
        open_folder(parent);
        for (size_t i = 0; i < items_.size(); ++i)
            if (items_[i].path == came_from) list_.sel = static_cast<int>(i);
        list_.clamp(static_cast<int>(items_.size()), rows());
    }

    Item* current() { return list_.sel < static_cast<int>(items_.size()) ? &items_[list_.sel] : nullptr; }

    void toggle_expand(Item& it, bool open) {
        if (it.kind != ItemKind::File) return;
        if (it.subsong_count <= 1) {
            // Index on first look so the subsong count is known.
            if (open && app.scanner().index_file(it.path)) {
                auto rows = app.db().subsongs_for_path(it.path);
                it.subsong_count = std::max<int>(1, static_cast<int>(rows.size()));
            }
            if (it.subsong_count <= 1) return;
        }
        if (open) expanded_.insert(it.path);
        else expanded_.erase(it.path);
        refresh();
    }

    // ---- selection ----

    // The ticked tunes, each ticked folder as one group.
    std::vector<QueueItem> selected_items(int& left_out) {
        std::vector<QueueItem> out;
        left_out = 0;
        for (auto& k : ticked_) {
            if (vfs_is_dir(k.first)) {
                int left = 0;
                auto items = app.player().folder_items(k.first, &left);
                out.insert(out.end(), items.begin(), items.end());
                left_out += left;
            } else {
                for (long id : app.player().ids_for({k})) {
                    QueueItem item;
                    item.id = id;
                    out.push_back(item);
                }
            }
        }
        return out;
    }

    // `fn` gets the tunes and their count as text.
    void with_selection(const std::function<void(const std::vector<QueueItem>&, const std::string&)>& fn) {
        if (ticked_.empty()) {
            app.toast("Nothing ticked");
            return;
        }
        int left_out = 0;
        auto items = selected_items(left_out);
        fn(items, App::tunes_text(items.size(), left_out));
        ticked_.clear();
        selecting_ = false;
    }

    static std::vector<long> ids_of(const std::vector<QueueItem>& items) {
        std::vector<long> ids;
        for (auto& it : items) ids.push_back(it.id);
        return ids;
    }

    void selection_menu() {
        std::string n = std::to_string(ticked_.size()) + " ticked";
        using Items = std::vector<QueueItem>;
        app.menu(n, {
            {"Play now", [this] { with_selection([this](const Items& items, const std::string&) {
                 if (app.player().play_items(items)) app.show_now_playing();
                 else app.toast("Nothing playable there"); }); }},
            {"Play next", [this] { with_selection([this](const Items& items, const std::string& n) {
                 app.player().enqueue(items, true);
                 app.toast(n + " up next"); }); }},
            {"Add to queue", [this] { with_selection([this](const Items& items, const std::string& n) {
                 app.player().enqueue(items, false);
                 app.toast("Added " + n + " to the queue"); }); }},
            {"New playlist", [this] { with_selection([this](const Items& items, const std::string& n) {
                 std::string name = app.db().next_playlist_name();
                 long id = app.db().create_playlist(name);
                 app.db().add_to_playlist(id, ids_of(items));
                 app.toast("Made " + name + " with " + n); }); }},
            {"Add to playlist...", [this] {
                 app.push(make_pick_playlist(app, [this](long pid) {
                     with_selection([this, pid](const Items& items, const std::string& n) {
                         app.db().add_to_playlist(pid, ids_of(items));
                         app.toast("Added " + n); });
                 })); }},
            {"Clear ticks", [this] { ticked_.clear(); selecting_ = false; }},
        });
    }

    // What "this folder" means: the highlighted one, or the open one.
    std::string target_folder() {
        Item* it = current();
        return it && is_folder(*it) ? it->path : folder_;
    }

    static bool is_folder(const Item& it) { return it.kind == ItemKind::Dir || it.kind == ItemKind::Root; }

    void main_menu() {
        std::vector<MenuItem> items;
        Item* it = current();
        if (it && (it->kind == ItemKind::File || it->kind == ItemKind::Subsong))
            items.push_back({it->hidden ? "Unhide" : "Hide", [this, path = it->path, hide = !it->hidden] { app.set_hidden(path, hide); }});
        std::string folder = target_folder();
        if (app.player().has_current())
            items.push_back({"Locate Now Playing", [this] { app.locate(app.player().current()->path); }});
        if (!folder.empty())
            items.push_back({"Random play: " + basename_of(folder), [this, folder] {
                if (app.player().start_shuffle(folder)) app.show_now_playing();
                else app.toast(app.player().error());
            }});
        if (app.player().shuffling())
            items.push_back({"Stop random play", [this] { app.player().stop_shuffle(); app.toast("Random play off"); }});
        items.push_back({"Playlists", [this] { app.push(make_playlists(app)); }});
        items.push_back({"Screen off", [this] { app.screen_off(); }});
        items.push_back({"Library and database", [this] { app.push(make_library(app)); }});
        items.push_back({"Settings", [this] { app.push(make_settings(app)); }});
        items.push_back({"Quit", [this] { app.confirm("Quit TrackerPals? The music stops.", [this] { app.quit(); }); }});
        app.menu("TrackerPals", items);
    }

    void show_info() {
        Item* it = current();
        if (it && (it->kind == ItemKind::File || it->kind == ItemKind::Subsong))
            app.push(make_info(app, it->path, it->kind == ItemKind::Subsong ? it->subsong : -1, false));
    }

    void cycle_sort() {
        sort_ = next_sort(sort_);
        app.set_setting_int("sort", static_cast<int>(sort_));
        refresh();
        app.toast(std::string("Sort: ") + sort_label(sort_), 1.2);
    }

    void cycle_show() {
        Show s = next_show(current_show());
        set_show(s);
        app.set_setting_int("show", static_cast<int>(s));
        refresh();
        app.toast(std::string("Filter: ") + show_label(s), 1.2);
    }

    void key(Btn b) override {
        int n = static_cast<int>(items_.size());
        if (list_.key(b, n, rows())) {
            scroll_start_ = -1;
            remember();
            return;
        }
        Item* it = current();
        switch (b) {
            case Btn::A:
                if (!it) break;
                if (selecting_) {
                    tick(*it);
                } else if (it->kind == ItemKind::Dir || it->kind == ItemKind::Root) {
                    open_folder(it->path);
                } else {
                    std::vector<std::string> files;
                    for (auto& i : items_)
                        if (i.kind == ItemKind::File) files.push_back(i.path);
                    app.play_file(it->path, it->kind == ItemKind::Subsong ? it->subsong : -1, files);
                }
                break;
            case Btn::B:
                if (selecting_) {
                    selecting_ = false;
                    ticked_.clear();
                } else {
                    go_up();
                }
                break;
            case Btn::Right:
                if (!it) break;
                if (it->kind == ItemKind::File) toggle_expand(*it, true);
                else if (it->kind == ItemKind::Dir || it->kind == ItemKind::Root) open_folder(it->path);
                break;
            case Btn::Left:
                if (it && it->kind == ItemKind::Subsong) {
                    std::string p = it->path;
                    expanded_.erase(p);
                    refresh();
                    for (size_t i = 0; i < items_.size(); ++i)
                        if (items_[i].path == p) list_.sel = static_cast<int>(i);
                    list_.clamp(static_cast<int>(items_.size()), rows());
                } else if (it && it->expanded) {
                    toggle_expand(*it, false);
                } else {
                    go_up();
                }
                break;
            case Btn::X:
                if (it && it->kind != ItemKind::Root) {
                    selecting_ = true;
                    tick(*it);
                }
                break;
            case Btn::Y:
                if (selecting_ && !ticked_.empty()) selection_menu();
                else main_menu();
                break;
            case Btn::Select: cycle_sort(); break;
            case Btn::L2: cycle_show(); break;
            case Btn::R2:
                if (it && is_folder(*it)) app.play_folder(it->path);
                break;
            case Btn::HoldX: show_info(); break;
            default: break;
        }
        remember();
    }

    void tick(const Item& it) {
        auto k = it.kind == ItemKind::File ? std::make_pair(it.path, -1) : it.key();
        if (it.kind == ItemKind::Dir) k = {it.path, -1};
        if (ticked_.count(k)) ticked_.erase(k);
        else ticked_.insert(k);
        if (ticked_.empty()) selecting_ = false;
    }

    void remember() {
        app.set_setting_int("last_sel", list_.sel);
    }

    void draw_row(Gfx& g, const Item& it, int y, bool sel, double t) {
        if (sel) g.fill(0, y, g.w(), kRowH, theme::SELECTED);
        int x = 10;
        bool ticked = ticked_.count(it.kind == ItemKind::Dir ? std::make_pair(it.path, -1) : it.key()) > 0 ||
                      (it.kind == ItemKind::Subsong && ticked_.count({it.path, -1}));
        if (selecting_) {
            Color c = ticked ? theme::ACCENT : theme::STAR_OFF;
            g.fill(x, y + 10, 16, 16, c);
            if (!ticked) g.fill(x + 2, y + 12, 12, 12, sel ? theme::SELECTED : theme::BG);
            x += 26;
        }
        int right = g.w() - 12;
        if (it.kind == ItemKind::Dir || it.kind == ItemKind::Root) {
            draw_folder_icon(g, x + 8, y + 6, theme::ACCENT_DIM);
            x += 50;
            std::string name = it.kind == ItemKind::Root ? it.path : it.name;
            if (!it.label.empty()) {  // a zip, browsed like a folder
                app.draw_chip(g, right - kChipW, y + 7, kChipW, 22, it.label);
                right -= kChipW + 10;
            } else {
                name += kFolderMark;
            }
            g.text_fit(x, y + 8, right - x, name, 18, theme::TEXT, sel ? t - scroll_t0(t) : -1);
            return;
        }
        if (it.kind == ItemKind::Subsong) {
            x += 24;
            g.text(x, y + 9, "#" + std::to_string(it.subsong + 1), 16, theme::TEXT_DIM);
            x += 44;
        } else {
            app.draw_chip(g, x, y + 7, kChipW, 22, it.label);
            x += kChipW + 10;
        }
        // right side: rating, last played, subsong pill
        if (it.rating) {
            app.draw_stars(g, right - 70, y + 10, it.rating, 14);
            right -= 78;
        }
        if (sort_ == Sort::Recent || sort_ == Sort::Least) {
            std::string when = fmt_played(it.last_played);
            int w = g.text_width(when, 14);
            g.text(right - w, y + 11, when, 14, theme::TEXT_DIM);
            right -= w + 10;
        }
        if (it.kind == ItemKind::File && it.subsong_count > 1) {
            std::string pill = std::to_string(it.subsong_count) + (it.expanded ? " \xe2\x96\xbc" : " \xe2\x96\xb6");
            int w = g.text_width(pill, 14) + 14;
            g.fill(right - w, y + 8, w, 20, theme::PANEL_HI);
            g.text(right - w / 2, y + 10, pill, 14, theme::TEXT, Align::Center);
            right -= w + 8;
        }
        std::string name = it.name;
        if (it.kind == ItemKind::File) {  // the chip already shows the extension
            name = without_extension(name, it.label);
        }
        if (it.hidden && it.kind == ItemKind::File) x += app.draw_hidden(g, x, y + 8);
        g.text_fit(x, y + 8, right - x, name, 18, it.hidden ? theme::HIDDEN_NAME : sel ? theme::TEXT : Color{200, 205, 216},
                   sel ? t - scroll_t0(t) : -1);
    }

    double scroll_t0(double t) {
        if (scroll_start_ < 0) scroll_start_ = t;
        return scroll_start_;
    }

    void draw(Gfx& g, double t) override {
        std::string title = app.folder_label(folder_);
        if (selecting_) title = std::to_string(ticked_.size()) + " ticked";
        std::string right = app.bg().status();
        if (right.empty()) {
            if (current_show() != Show::Chip) right = std::string("L2 Filter: ") + show_label(current_show()) + "   ";
            right += std::string(kSelectSign) + " Sort: " + sort_label(sort_);
        }
        app.draw_header(g, title, right, !selecting_);
        int y0 = kHeaderH;
        int n = static_cast<int>(items_.size());
        int r = rows();
        list_.clamp(n, r);
        if (n == 0) {
            draw_empty(g, y0, folder_.empty() ? "No music folder found" : "Nothing playable here");
            if (folder_.empty())
                g.text(g.w() / 2, y0 + 90, kMusicHint, 15, theme::TEXT_DIM, Align::Center);
        }
        for (int i = list_.top, row = 0; i < n && row < r; ++i, ++row) {
            int y = y0 + row * kRowH;
            if (row % 2 && i != list_.sel) g.fill(0, y, g.w(), kRowH, theme::ROW_ALT);
            draw_row(g, items_[i], y, i == list_.sel, t);
        }
        list_.draw_scrollbar(g, y0, r * kRowH, n, r);
        if (app.player().has_current()) app.draw_mini_player(g, kScreenH - kHintsH - kMiniH, t);
    }

    std::string hints() override {
        if (selecting_) return "X Tick   Y Actions   L2 Filter";
        Item* it = current();
        std::string extra;
        if (it && (it->kind == ItemKind::Subsong || it->expanded)) extra = "\xe2\x86\x90 Collapse   ";
        else if (it && it->kind == ItemKind::File && it->subsong_count > 1) extra = "\xe2\x86\x92 Expand   ";
        std::string info = it && !is_folder(*it) ? "HoldX Info   " : "";
        std::string play = it && is_folder(*it) ? "R2 Play folder   " : "";
        return extra + "X Tick   " + info + "Y Menu   " + play + "L2 Filter   FN1 Queue   FN2 Search";
    }

private:
    std::string folder_;
    std::vector<Item> items_;
    ListView list_;
    Sort sort_ = Sort::AZ;
    std::set<std::string> expanded_;
    std::set<std::pair<std::string, int>> ticked_;
    bool selecting_ = false;
    std::map<std::string, int> sel_memory_;
    double scroll_start_ = -1;
};

// ---- Now Playing -------------------------------------------------------

class NowPlayingScreen : public Screen {
public:
    explicit NowPlayingScreen(App& app) : Screen(app) {}
    bool animated() const override { return true; }
    bool is_now_playing() const override { return true; }

    int lanes_per_page(int channels) const {
        (void)channels;
        return 8;
    }

    void key(Btn b) override {
        Player& p = app.player();
        switch (b) {
            case Btn::A: case Btn::Start:
                p.toggle_pause();
                if (!p.has_current()) app.toast("The queue is empty");
                break;
            case Btn::B: app.pop(); break;
            case Btn::Up: rate(+1); break;
            case Btn::Down: rate(-1); break;
            case Btn::Left: p.seek(std::max(0.0, p.position() - 10)); break;
            case Btn::Right:
                if (p.current() && family_of(p.current()->path) == Family::Sid) app.toast("SID tunes can't skip ahead");
                else p.seek(p.position() + 10);
                break;
            case Btn::L1: case Btn::R1: case Btn::L2: case Btn::R2:
                if (!app.skip(b)) app.toast("End of the queue");
                page_ = 0;
                break;
            case Btn::X: show_info(true); break;
            case Btn::Y: menu(); break;
            case Btn::HoldX: show_info(false); break;
            case Btn::HoldY: ++page_; break;
            default: break;
        }
    }
    bool wants_hold(Btn b) const override {
        return app.player().has_current() && (b == Btn::X || (b == Btn::Y && pages_ > 1));
    }

    void rate(int delta) {
        Player& p = app.player();
        if (!p.current() || !p.current()->subsong_id) return;
        int r = p.rating() + delta;
        if (r < 0 || r > 5) {
            if (app.repeating()) return;  // holding the button stops at the end
            r = r < 0 ? 5 : 0;
        }
        p.set_rating(r);
    }

    void menu() {
        Player& p = app.player();
        std::vector<MenuItem> items;
        items.push_back({"Visualizer", [this] { app.push(make_visualizer(app)); }});
        if (p.current() && pages_ > 1)
            items.push_back({"Next channels  (" + std::to_string(page_ + 1) + "/" + std::to_string(pages_) + ")", [this] { ++page_; }, "HoldY"});
        if (p.shuffling()) items.push_back({"Stop random play", [this] { app.player().stop_shuffle(); }});
        if (p.current() && p.current()->subsong_id) {
            items.push_back({"Add to playlist...", [this] {
                long id = app.player().current()->subsong_id;
                app.push(make_pick_playlist(app, [this, id](long pid) {
                    app.db().add_to_playlist(pid, {id});
                    app.toast("Added");
                }));
            }});
            items.push_back({"Clear rating", [this] { app.player().set_rating(0); }});
        }
        if (p.current()) {
            bool hidden = app.db().is_hidden(p.current()->path);
            items.push_back({hidden ? "Unhide" : "Hide", [this, path = p.current()->path, hidden] { app.set_hidden(path, !hidden); }});
        }
        items.push_back({"Screen off", [this] { app.screen_off(); }});
        items.push_back({"Stop", [this] { app.player().stop(); app.pop(); }});
        app.menu("Now Playing", items);
    }

    void show_info(bool notes) {
        const NowPlaying* now = app.player().current();
        if (now) app.push(make_info(app, now->path, now->subsong, notes));
    }

    static std::string cell_text(const std::string& cell, int chars) {
        if (static_cast<int>(cell.size()) <= chars) return cell;
        std::string out;
        size_t start = 0;
        while (start <= cell.size()) {
            size_t sp = cell.find(' ', start);
            std::string part = cell.substr(start, sp == std::string::npos ? std::string::npos : sp - start);
            std::string next = out.empty() ? part : out + " " + part;
            if (static_cast<int>(next.size()) > chars) break;
            out = next;
            if (sp == std::string::npos) break;
            start = sp + 1;
        }
        if (out.empty()) out = cell.substr(0, static_cast<size_t>(chars));
        return out;
    }

    void draw(Gfx& g, double t) override {
        Player& p = app.player();
        const NowPlaying* now = p.current();
        std::string right = p.shuffling() ? "Random: " + basename_of(p.shuffle_folder()) : "";
        app.draw_header(g, "Now Playing", right);
        if (!now) {
            draw_empty(g, kHeaderH + 80, "Nothing playing");
            return;
        }
        Snapshot snap;
        bool has = p.snapshot(snap);
        const Song& song = *now->song;

        // title block
        int y = kHeaderH + 6;
        int sub_w = 0;
        if (song.subsong_count > 1) {
            std::string s = "\xe2\x97\x80 " + std::to_string(now->subsong + 1) + "/" + std::to_string(song.subsong_count) + " \xe2\x96\xb6";
            sub_w = g.text_width(s, 16) + 12;
            g.text(g.w() - 10, y + 4, s, 16, theme::TEXT_DIM, Align::Right);
        }
        g.text_fit(10, y, g.w() - 20 - sub_w, song.title, 22, theme::TEXT, t, true);
        y += 32;
        app.draw_chip(g, 10, y, kChipW, 20, label_for(now->path));
        std::string who = without_extension(basename_of(now->path), label_for(now->path));
        if (song.author.find_first_not_of(' ') != std::string::npos) who = song.author + " [" + who + "]";
        g.text_fit(kChipW + 20, y + 1, g.w() - kChipW - 130, who, 16, theme::TEXT_DIM, t, 2);
        app.draw_stars(g, g.w() - 104, y + 1, p.rating(), 17);
        y += 28;

        // oscilloscope
        int scope_h = 46;
        g.fill(0, y, g.w(), scope_h, theme::PANEL);
        int mid = y + scope_h / 2;
        g.hline(0, mid, g.w(), theme::PANEL_HI);
        if (has && snap.wave.size() > 1) {
            int n = static_cast<int>(snap.wave.size());
            int px = 0, py = mid;
            for (int i = 0; i < n; ++i) {
                int x = i * (g.w() - 1) / (n - 1);
                int yy = mid - static_cast<int>(std::max(-1.0f, std::min(1.0f, snap.wave[i] * 1.6f)) * scope_h * 0.45f);
                if (i) g.line(px, py, x, yy, theme::GOOD, 2);
                px = x;
                py = yy;
            }
        }
        y += scope_h + 4;

        // channel lanes
        int footer_h = 34;
        int lanes_h = kScreenH - kHintsH - footer_h - y;
        draw_lanes(g, 0, y, g.w(), lanes_h, song, has ? &snap : nullptr);

        // progress
        int fy = kScreenH - kHintsH - footer_h;
        g.fill(0, fy, g.w(), footer_h, theme::PANEL);
        double pos = has ? snap.position : 0;
        int bx = 80, bw = g.w() - 160, by = fy + 13;
        g.fill(bx, by, bw, 8, theme::PANEL_HI);
        if (song.duration > 0) g.fill(bx, by, static_cast<int>(bw * std::max(0.0, std::min(1.0, pos / song.duration))), 8, theme::ACCENT);
        double loop = song.loop_end - song.loop_start;
        if (song.duration > 0 && song.loop_start >= 0 && loop > 0 && (song.loop_start > 0.5 || song.loop_plays > 1)) {
            // The part that repeats: a line under the bar, with a post at each
            // end. Each time it plays again: the same above the bar. Neighbours
            // share their post, as there is no pause between them.
            // In screen pixels, a whole number for each time, so all are the same width.
            double per_second = (g.px(bx + bw) - g.px(bx)) / song.duration;
            int width = std::max(1, static_cast<int>(std::lround(loop * per_second)));
            int end = g.px(bx) + static_cast<int>(std::lround((song.loop_start + song.loop_plays * loop) * per_second));
            int thick = g.px(2), tall = g.px(13), last = g.px(bx + bw);
            for (int i = 0; i < song.loop_plays; ++i) {
                int from = end - (song.loop_plays - i) * width, to = std::min(last, from + width);
                if (from >= last) break;  // the tune is cut off before
                int a = from - thick / 2, b = to - thick / 2 + thick;
                int top = g.px(i ? by - 5 : by);
                g.fill_px(a, i ? top : top + tall - thick, b - a, thick, theme::GOOD);
                g.fill_px(a, top, thick, tall, theme::GOOD);
                g.fill_px(b - thick, top, thick, tall, theme::GOOD);
            }
        }
        g.text(bx - 10, fy + 8, fmt_time(pos), 15, theme::TEXT_DIM, Align::Right);
        g.text(bx + bw + 10, fy + 8, fmt_time(song.duration), 15, theme::TEXT_DIM);
        if (p.paused()) {
            g.fill(14, fy + 9, 5, 16, theme::ACCENT);
            g.fill(24, fy + 9, 5, 16, theme::ACCENT);
        } else {
            g.triangle(14, fy + 8, 14, fy + 25, 30, fy + 16, theme::GOOD);
        }
    }

    void draw_lanes(Gfx& g, int x0, int y0, int w, int h, const Song& song, const Snapshot* snap) {
        std::vector<std::string> names = song.channel_names;
        if (names.empty()) names = {"Mix"};
        int nch = static_cast<int>(names.size());
        int mono = 13;
        g.mono(0, -100, "0", mono, theme::TEXT);  // make sure the glyph width is known
        int cw = g.mono_width(mono);
        bool pattern = snap && snap->has_pattern;
        bool notes = snap && snap->has_notes;
        // Wide cells when few channels fit, narrower ones (note + instrument) for more.
        int per_page;
        if (pattern) {
            int full = 14 * cw + 8;
            per_page = std::max(1, w / full);
            if (nch > per_page) per_page = std::max(1, w / (7 * cw + 8));
            if (nch > per_page) per_page = std::max(1, w / (4 * cw + 6));
        } else {
            per_page = std::min(nch, 8);
        }
        int pages = std::max(1, (nch + per_page - 1) / per_page);
        page_ %= pages;
        pages_ = pages;
        int first = page_ * per_page;
        int shown = std::min(per_page, nch - first);
        int lane_w = w / std::max(1, shown);
        int header_h = 18, row_h = 15;
        int body_y = y0 + header_h, body_h = h - header_h;
        int centre_y = body_y + body_h / 2 - row_h / 2;
        g.fill(x0, centre_y, w, row_h, theme::CURRENT_ROW);

        if (notes) {
            double now = monotonic_seconds();
            if (now - last_note_push_ > 1.0 / 12) {
                note_history_.push_back(snap->notes);
                if (note_history_.size() > 40) note_history_.erase(note_history_.begin());
                last_note_push_ = now;
            }
        }
        for (int col = 0; col < shown; ++col) {
            int ch = first + col;
            int lx = x0 + col * lane_w;
            float level = 0;
            if (snap) {
                if (ch < static_cast<int>(snap->levels.size())) level = snap->levels[ch];
                else if (snap->levels.empty()) level = snap->master;
            }
            int bar_h = static_cast<int>(body_h * std::max(0.0f, std::min(1.0f, level)));
            if (bar_h > 0) g.blend(lx + 3, body_y + body_h - bar_h, lane_w - 6, bar_h, level > 0.9f ? theme::METER_HOT : theme::METER, 55);
            if (col) g.vline(lx, y0, h, theme::PANEL_HI);
            std::string label = names[ch].substr(0, static_cast<size_t>(std::max(1, lane_w / 8)));
            g.text(lx + lane_w / 2, y0 + 1, label, 12, theme::TEXT_DIM, Align::Center);
            int chars = std::max(3, (lane_w - 6) / std::max(1, cw));
            g.clip(lx + 1, body_y, lane_w - 2, body_h);
            if (pattern) {
                const PatternWindow& pw = snap->pattern;
                for (size_t i = 0; i < pw.rows.size(); ++i) {
                    int r = pw.first_row + static_cast<int>(i);
                    int yy = centre_y + (r - pw.current_row) * row_h;
                    if (yy < body_y - row_h || yy > body_y + body_h) continue;
                    if (ch < static_cast<int>(pw.rows[i].size()))
                        g.mono(lx + lane_w / 2, yy, cell_text(pw.rows[i][ch], chars), mono,
                               r == pw.current_row ? theme::TEXT : theme::TEXT_DIM, Align::Center);
                }
            } else if (notes) {
                int last = static_cast<int>(note_history_.size()) - 1;
                for (int i = 0; i <= last; ++i) {
                    int yy = centre_y + (i - last) * row_h;
                    if (yy < body_y - row_h) continue;
                    const auto& row = note_history_[i];
                    std::string s = ch < static_cast<int>(row.size()) ? row[ch] : "";
                    if (i > 0 && ch < static_cast<int>(note_history_[i - 1].size()) && note_history_[i - 1][ch] == s) s = "...";
                    g.mono(lx + lane_w / 2, yy, s, mono, i == last ? theme::TEXT : theme::TEXT_DIM, Align::Center);
                }
            }
            g.unclip();
        }
        if (pages > 1) {
            std::string s = "Channels " + std::to_string(first + 1) + "-" + std::to_string(first + shown) + " of " +
                            std::to_string(nch) + ", " + App::button_sign(g, "HoldY") + " to scroll";
            int tw = g.text_width(s, 12) + 10;
            g.fill(x0 + w - tw - 4, y0 + h - 18, tw, 16, theme::BG);
            g.text(x0 + w - 8, y0 + h - 17, s, 12, theme::TEXT_DIM, Align::Right);
        }
    }

    std::string hints() override {
        return std::string("\xe2\x86\x91\xe2\x86\x93 Rate   \xe2\x86\x90\xe2\x86\x92 Seek   L1/R1 Track   ") +
               (app.player().has_subsongs() ? "L2/R2 Subsong   " : "") +
               (app.player().has_current() ? "X Notes   HoldX Info   " : "") + "Y Menu";
    }

private:
    int page_ = 0, pages_ = 1;
    std::vector<std::vector<std::string>> note_history_;
    double last_note_push_ = 0;
};

// ---- lists of tunes: queue and playlists -------------------------------

class TuneListScreen : public Screen {
public:
    using Screen::Screen;

    int rows() const { return (kScreenH - kHeaderH - kHintsH) / kRowH; }

    void draw_row_back(Gfx& g, int y, int row, bool sel) {
        if (sel) g.fill(0, y, g.w(), kRowH, theme::SELECTED);
        else if (row % 2) g.fill(0, y, g.w(), kRowH, theme::ROW_ALT);
    }

    Color row_back(int y, bool sel) const {
        return sel ? theme::SELECTED : (y - kHeaderH) / kRowH % 2 ? theme::ROW_ALT : theme::BG;
    }

    void draw_marker(Gfx& g, int y) { g.triangle(10, y + 10, 10, y + 26, 22, y + 18, theme::ACCENT); }

    void draw_tune(Gfx& g, long id, int y, bool sel, bool playing, int indent, double t, bool played = false) {
        auto it = cache_.find(id);
        if (it == cache_.end()) {
            Described d;
            app.db().describe(id, d);
            it = cache_.emplace(id, d).first;
        }
        const Described& dd = it->second;
        bool missing = dd.path.empty();
        if (playing) draw_marker(g, y);
        int x = 30 + indent;
        app.draw_chip(g, x, y + 7, kChipW, 22, dd.format.substr(0, 4));
        if (played) g.blend(x, y + 7, kChipW, 22, row_back(y, sel), kPlayedShade);
        x += kChipW + 10;
        int right = g.w() - 12;
        if (dd.rating) {
            app.draw_stars(g, right - 70, y + 10, dd.rating, 14);
            if (played) g.blend(right - 72, y + 8, 74, 20, row_back(y, sel), kPlayedShade);
            right -= 78;
        }
        if (dd.duration > 0) {
            std::string tm = fmt_time(dd.duration);
            right -= g.text(right, y + 10, tm, 14, theme::TEXT_DIM, Align::Right) + 10;
        }
        if (dd.hidden) x += app.draw_hidden(g, x, y + 8);
        Color c = missing ? theme::STAR_OFF : dd.hidden || played ? theme::HIDDEN_NAME : (playing ? theme::ACCENT : sel ? theme::TEXT : Color{200, 205, 216});
        g.text_fit(x, y + 8, right - x, dd.title, 18, c, sel ? t - t0(t) : -1);
    }

    void draw_tunes(Gfx& g, const std::vector<long>& ids, double t) {
        int n = static_cast<int>(ids.size());
        int r = rows();
        list_.clamp(n, r);
        for (int i = list_.top, row = 0; i < n && row < r; ++i, ++row) {
            int y = kHeaderH + row * kRowH;
            draw_row_back(g, y, row, i == list_.sel);
            draw_tune(g, ids[i], y, i == list_.sel, false, 0, t);
        }
        list_.draw_scrollbar(g, kHeaderH, r * kRowH, n, r);
    }

    double t0(double t) {
        if (last_sel_ != list_.sel) {
            last_sel_ = list_.sel;
            scroll_start_ = t;
        }
        return scroll_start_;
    }

    bool animated() const override { return true; }

protected:
    static const int kPlayedShade = 150;  // over the colours of a tune the queue is past
    ListView list_;
    std::map<long, Described> cache_;
    int last_sel_ = -1;
    double scroll_start_ = 0;
};

// Tunes added with a folder show as one row that folds open, as subsongs do
// in the browser.
class QueueScreen : public TuneListScreen {
public:
    explicit QueueScreen(App& app) : TuneListScreen(app) {}
    bool is_queue() const override { return true; }

    void on_show() override {
        items_ = app.db().queue();
        hidden_ = app.db().hidden_in_queue();
        cache_.clear();
        build();
        if (first_show_) select(app.db().queue_position());
        first_show_ = false;
    }

    void key(Btn b) override {
        int n = static_cast<int>(rows_.size());
        if (list_.key(b, n, rows())) return;
        if (b == Btn::B) {
            app.pop();
            return;
        }
        if (!n) return;
        list_.clamp(n, rows());
        if (b == Btn::HoldX) {
            app.player().clear_queue();
            items_.clear();
            build();
            app.toast("Queue cleared");
            return;
        }
        const Row row = rows_[list_.sel];
        if (b == Btn::A) {
            app.player().stop_shuffle();
            if (app.player().play_queue_index(row.first)) app.show_now_playing();
            else app.toast("Nothing from here on can be played");
        } else if (b == Btn::Right && row.folder) {
            open_.insert(items_[row.first].group);
            build();
            int pos = app.db().queue_position();
            if (pos >= row.first && pos < row.end) {  // to what is playing, in the middle of the screen
                select(pos);
                list_.top = list_.sel - rows() / 2;
                list_.clamp(static_cast<int>(rows_.size()), rows());
            } else {  // both parts of a split group unfold, so this row may have moved
                for (size_t i = 0; i < rows_.size(); ++i)
                    if (rows_[i].folder && rows_[i].first == row.first) list_.sel = static_cast<int>(i);
                list_.clamp(static_cast<int>(rows_.size()), rows());
            }
        } else if (b == Btn::Left && items_[row.first].group) {
            open_.erase(items_[row.first].group);
            build();
            select(row.first);
        } else if (b == Btn::X) {
            remove(row);
        }
    }

    bool wants_hold(Btn b) const override { return b == Btn::X && !rows_.empty(); }

    void draw(Gfx& g, double t) override {
        app.draw_header(g, "Queue", App::tunes_text(static_cast<size_t>(shown_before(static_cast<int>(items_.size()))), 0));
        if (rows_.empty()) {
            draw_empty(g, kHeaderH + 40, "The queue is empty");
            return;
        }
        int n = static_cast<int>(rows_.size()), r = rows(), pos = app.db().queue_position();
        list_.clamp(n, r);
        for (int i = list_.top, line = 0; i < n && line < r; ++i, ++line) {
            int y = kHeaderH + line * kRowH;
            const Row& row = rows_[i];
            bool sel = i == list_.sel;
            draw_row_back(g, y, line, sel);
            if (!row.folder) {
                draw_tune(g, items_[row.first].id, y, sel, row.first == pos, row.inside ? 24 : 0, t, row.first < pos);
                continue;
            }
            bool playing = pos >= row.first && pos < row.end, played = row.end <= pos;
            bool open = open_.count(items_[row.first].group) > 0;
            if (playing) draw_marker(g, y);
            const std::string& source = items_[row.first].folder;
            bool song = is_playable(source);  // the subsongs of one file
            bool list = source.compare(0, strlen(kPlaylistSource), kPlaylistSource) == 0;
            if (list) song = false;
            if (song) app.draw_chip(g, 30, y + 7, kChipW, 22, label_for(source));
            else if (list) draw_list_icon(g, 38, y + 6, theme::ACCENT_DIM);
            else draw_folder_icon(g, 38, y + 6, theme::ACCENT_DIM);
            std::string pill = (playing ? std::to_string(shown_before(pos + 1) - shown_before(row.first)) + "/" : "") + std::to_string(row.count) +
                               (open ? " \xe2\x96\xbc" : " \xe2\x96\xb6");
            if (played) g.blend(30, y + 6, kChipW, 24, row_back(y, sel), kPlayedShade);
            int w = g.text_width(pill, 14) + 14, right = g.w() - 12;
            g.fill(right - w, y + 8, w, 20, theme::PANEL_HI);
            g.text(right - w / 2, y + 10, pill, 14, played ? theme::HIDDEN_NAME : theme::TEXT, Align::Center);
            right -= w + 8;
            g.text_fit(kChipW + 40, y + 8, right - kChipW - 40, source_name(source), 18,
                       playing ? theme::ACCENT : played ? theme::HIDDEN_NAME : theme::TEXT, sel ? t - t0(t) : -1);
        }
        list_.draw_scrollbar(g, kHeaderH, r * kRowH, n, r);
    }

    std::string hints() override {
        std::string fold;
        if (list_.sel < static_cast<int>(rows_.size())) {
            const Row& row = rows_[list_.sel];
            bool open = open_.count(items_[row.first].group) > 0;
            if (row.folder && !open) fold = "\xe2\x86\x92 Expand   ";
            else if (row.folder || row.inside) fold = "\xe2\x86\x90 Collapse   ";
        }
        return "A Play from here   " + fold + "X Remove   HoldX Clear queue   B Back";
    }

private:
    struct Row {
        int first = 0;        // index in the queue
        int end = 0;          // index after its last tune
        int count = 1;        // tunes shown, for a folder
        bool folder = false;  // the folder's own row
        bool inside = false;  // a tune of an open folder
    };

    static std::string source_name(const std::string& source) {
        size_t n = strlen(kPlaylistSource);
        if (source.compare(0, n, kPlaylistSource) == 0) return source.substr(n);
        return is_playable(source) ? stem_of(basename_of(source)) : basename_of(source);
    }

    bool shown(int i) const { return !hidden_.count(items_[i].id); }
    // How many entries before this one aren't hidden.
    int shown_before(int i) const { return shown_before_[std::max(0, std::min(i, static_cast<int>(items_.size())))]; }

    // Hidden files stay in the queue, in case they are unhidden, but get no row.
    void build() {
        rows_.clear();
        int n = static_cast<int>(items_.size());
        shown_before_.assign(1, 0);
        for (int i = 0; i < n; ++i) shown_before_.push_back(shown_before_.back() + (shown(i) ? 1 : 0));
        for (int i = 0; i < n;) {
            Row row;
            row.first = i;
            row.end = i + 1;
            if (!items_[i].group) {
                if (shown(i)) rows_.push_back(row);
                ++i;
                continue;
            }
            int end = i;
            while (end < n && items_[end].group == items_[i].group) ++end;
            row.end = end;
            row.count = shown_before(end) - shown_before(i);
            row.folder = true;
            if (!row.count) {
                i = end;
                continue;
            }
            rows_.push_back(row);
            if (open_.count(items_[i].group)) {
                for (int k = i; k < end; ++k) {
                    if (!shown(k)) continue;
                    Row tune;
                    tune.first = k;
                    tune.end = k + 1;
                    tune.inside = true;
                    rows_.push_back(tune);
                }
            }
            i = end;
        }
        list_.clamp(static_cast<int>(rows_.size()), rows());
    }

    // Highlights the row that shows this queue entry.
    void select(int index) {
        for (size_t i = 0; i < rows_.size(); ++i) {
            const Row& row = rows_[i];
            bool open = row.folder && open_.count(items_[row.first].group);
            if (index >= row.first && index < row.end && !open) list_.sel = static_cast<int>(i);
        }
        list_.clamp(static_cast<int>(rows_.size()), rows());
    }

    void remove(const Row& row) {
        int pos = app.db().queue_position(), end = row.end;
        std::string name = source_name(items_[row.first].folder);
        items_.erase(items_.begin() + row.first, items_.begin() + end);
        app.db().set_queue(items_);
        // What plays next stays the same, also when the current tune goes.
        if (pos >= end) app.db().set_queue_position(pos - (end - row.first));
        else if (pos >= row.first) app.db().set_queue_position(row.first - 1);
        build();
        if (row.folder) app.toast("Removed " + name + " (" + App::tunes_text(static_cast<size_t>(row.count), 0) + ")");
    }

    std::vector<QueueItem> items_;
    std::set<long> hidden_;          // subsong ids
    std::vector<int> shown_before_;  // for every index
    std::vector<Row> rows_;
    std::set<long> open_;  // groups folded open
    bool first_show_ = true;
};

class PlaylistScreen : public TuneListScreen {
public:
    PlaylistScreen(App& app, PlaylistRow pl) : TuneListScreen(app), pl_(std::move(pl)) {}

    void on_show() override {
        ids_ = pl_.dynamic() ? app.db().starred(pl_.min_stars, pl_.max_stars) : app.db().playlist_items(pl_.id);
        cache_.clear();
    }

    void key(Btn b) override {
        int n = static_cast<int>(ids_.size());
        if (list_.key(b, n, rows())) return;
        if (b == Btn::B) {
            app.pop();
        } else if (b == Btn::A && n) {
            app.play_playlist(pl_.name, ids_, static_cast<size_t>(list_.sel));
        } else if (b == Btn::Y) {
            std::vector<MenuItem> items = {
                {"Play all", [this] { if (!ids_.empty()) app.play_playlist(pl_.name, ids_); }},
                {"Add all to queue", [this] {
                     app.player().enqueue(app.player().playlist_group(pl_.name, ids_), false);
                     app.toast("Added " + App::tunes_text(ids_.size(), 0) + " to the queue"); }},
            };
            if (!pl_.dynamic())
                items.push_back({"Delete playlist", [this] {
                    app.confirm("Delete " + pl_.name + "? The files stay.", [this] {
                        app.db().delete_playlist(pl_.id);
                        app.pop();
                    });
                }});
            app.menu(pl_.name, items);
        }
    }

    void draw(Gfx& g, double t) override {
        app.draw_header(g, pl_.name, std::to_string(ids_.size()) + " tunes");
        if (ids_.empty()) {
            draw_empty(g, kHeaderH + 40, pl_.dynamic() ? "No tunes with these stars yet" : "This playlist is empty");
            return;
        }
        draw_tunes(g, ids_, t);
    }

    std::string hints() override { return "A Play from here   Y Menu   B Back"; }

private:
    PlaylistRow pl_;
    std::vector<long> ids_;
};

class PlaylistsScreen : public Screen {
public:
    PlaylistsScreen(App& app, std::function<void(long)> on_pick)
        : Screen(app), on_pick_(std::move(on_pick)) {}

    int rows() const { return (kScreenH - kHeaderH - kHintsH) / kRowH; }
    void on_show() override { load(); }
    void load() {
        lists_ = app.db().playlists();
        if (on_pick_) return;
        // Always up to date: they list whatever has these stars now.
        std::vector<PlaylistRow> stars;
        for (auto& s : {std::make_pair(5, 5), std::make_pair(4, 4), std::make_pair(4, 5)}) {
            PlaylistRow pl;
            pl.min_stars = s.first;
            pl.max_stars = s.second;
            pl.name = s.first == s.second ? std::to_string(s.first) + " stars" : "5 + 4 stars";
            pl.count = static_cast<int>(app.db().starred(s.first, s.second).size());
            stars.push_back(pl);
        }
        lists_.insert(lists_.begin(), stars.begin(), stars.end());
    }
    int count() const { return static_cast<int>(lists_.size()) + (on_pick_ ? 1 : 0); }

    void key(Btn b) override {
        int n = count();
        if (list_.key(b, n, rows())) return;
        if (b == Btn::B) {
            app.pop();
            return;
        }
        if (on_pick_) {
            if (b != Btn::A || !n) return;
            long id;
            if (list_.sel == 0) id = app.db().create_playlist(app.db().next_playlist_name());
            else id = lists_[list_.sel - 1].id;
            auto pick = on_pick_;
            app.pop();
            pick(id);
            return;
        }
        if (b == Btn::A && n) {
            app.push(std::unique_ptr<Screen>(new PlaylistScreen(app, lists_[list_.sel])));
        } else if (b == Btn::Y && n && !lists_[list_.sel].dynamic()) {
            PlaylistRow pl = lists_[list_.sel];
            app.menu(pl.name, {{"Delete playlist", [this, pl] {
                app.confirm("Delete " + pl.name + "? The files stay.", [this, pl] {
                    app.db().delete_playlist(pl.id);
                    load();
                });
            }}});
        }
    }

    void draw(Gfx& g, double) override {
        app.draw_header(g, on_pick_ ? "Add to playlist" : "Playlists");
        int n = count();
        if (!n) {
            draw_empty(g, kHeaderH + 40, "No playlists yet");
            g.text(g.w() / 2, kHeaderH + 130, "Tick tunes with " + App::button_sign(g, "X") + " in the file manager, then " + App::button_sign(g, "Y") + " and New playlist", 15,
                   theme::TEXT_DIM, Align::Center);
            return;
        }
        int r = rows();
        list_.clamp(n, r);
        for (int i = list_.top, row = 0; i < n && row < r; ++i, ++row) {
            int y = kHeaderH + row * kRowH;
            if (i == list_.sel) g.fill(0, y, g.w(), kRowH, theme::SELECTED);
            if (on_pick_ && i == 0) {
                g.text(20, y + 8, "+ New playlist", 18, theme::ACCENT);
                continue;
            }
            const PlaylistRow& pl = lists_[i - (on_pick_ ? 1 : 0)];
            g.text_fit(20, y + 8, g.w() - 140, pl.name, 18, pl.dynamic() ? theme::STAR : theme::TEXT);
            g.text(g.w() - 16, y + 10, App::tunes_text(static_cast<size_t>(pl.count), 0), 15, theme::TEXT_DIM, Align::Right);
        }
        list_.draw_scrollbar(g, kHeaderH, r * kRowH, n, r);
    }

    std::string hints() override { if (on_pick_) return "A Choose   B Cancel";
        bool own = list_.sel < static_cast<int>(lists_.size()) && !lists_[list_.sel].dynamic();
        return std::string("A Open   ") + (own ? "Y Menu   " : "") + "B Back"; }

private:
    std::function<void(long)> on_pick_;
    std::vector<PlaylistRow> lists_;
    ListView list_;
};

// ---- settings ----------------------------------------------------------

class SettingsScreen : public Screen {
public:
    explicit SettingsScreen(App& app) : Screen(app) {}

    struct Option {
        std::string label;
        std::string key;
        std::vector<std::string> names;
        std::vector<int> values;
        int fallback;
    };

    std::vector<Option> options() const {
        return {
            {"SID engine", "sid_engine", kSidNames, {0, 1, 2, 3}, 3},
            {"Tracker interpolation", "mpt_taps", {"8-tap sinc (best)", "Cubic", "Linear", "None"}, {8, 4, 2, 1}, 8},
            {"Screen off while playing", "screen_off_min", {"Never", "After 1 minute", "After 2 minutes", "After 5 minutes", "After 10 minutes"}, {0, 1, 2, 5, 10}, 2},
            {"Looped section plays", "loop_passes", {"1 time", "2 times", "3 times"}, {1, 2, 3}, 2},
            {"Tunes that never end play for", "default_seconds", {"2 minutes", "3 minutes", "5 minutes", "10 minutes"}, {120, 180, 300, 600}, 180},
            {std::string("Take a screenshot with ") + kSelectSign + " + " + kStartSign, "screenshots", {"Off", "On"}, {0, 1}, 1},
            {"Skip with L1/R1 and L2/R2 while the screen is off", "dark_skip", {"Off", "On"}, {0, 1}, 0},
        };
    }

    void key(Btn b) override {
        auto opts = options();
        int n = static_cast<int>(opts.size());
        if (list_.key(b, n, n)) return;
        if (b == Btn::B) {
            app.pop();
            return;
        }
        if (b != Btn::Left && b != Btn::Right && b != Btn::A) return;
        const Option& o = opts[list_.sel];
        int cur = app.setting_int(o.key, o.fallback);
        int idx = 0;
        for (size_t i = 0; i < o.values.size(); ++i)
            if (o.values[i] == cur) idx = static_cast<int>(i);
        int m = static_cast<int>(o.values.size());
        idx = (idx + (b == Btn::Left ? m - 1 : 1)) % m;
        app.set_setting_int(o.key, o.values[idx]);
        app.apply_engine_settings();
    }

    void draw(Gfx& g, double) override {
        app.draw_header(g, "Settings");
        auto opts = options();
        int y = kHeaderH + 10;
        for (size_t i = 0; i < opts.size(); ++i) {
            bool sel = static_cast<int>(i) == list_.sel;
            int h = 48;
            if (sel) g.fill(0, y, g.w(), h, theme::SELECTED);
            const Option& o = opts[i];
            int cur = app.setting_int(o.key, o.fallback);
            std::string name = "?";
            for (size_t k = 0; k < o.values.size(); ++k)
                if (o.values[k] == cur) name = o.names[k];
            g.text(20, y + 3, o.label, 15, theme::TEXT_DIM);
            g.text(20, y + 20, "\xe2\x97\x80  " + name + "  \xe2\x96\xb6", 18, sel ? theme::ACCENT : theme::TEXT);
            y += h + 4;
        }
        // How hard the current tune is on the CPU, for choosing an engine.
        const AudioStats& st = app.player().output().stats;
        g.text(20, kScreenH - kHintsH - 48, "Audio load " + std::to_string(st.load_pct) + "% of the time available, peak " +
               std::to_string(st.peak_load_pct) + "%, late buffers " + std::to_string(st.late), 14, theme::TEXT_DIM);
        g.text(20, kScreenH - kHintsH - 26, "Engine changes apply from the next tune.", 14, theme::TEXT_DIM);
    }

    std::string hints() override { return "\xe2\x86\x90\xe2\x86\x92 Change   A Choose   B Back"; }

private:
    ListView list_;
};

// ---- info and artist notes ----------------------------------------------

std::string fmt_size(long bytes) {
    char buf[48];
    if (bytes < 1024) snprintf(buf, sizeof buf, "%ld bytes", bytes);
    else if (bytes < 1024 * 1024) snprintf(buf, sizeof buf, "%.1f KB", bytes / 1024.0);
    else snprintf(buf, sizeof buf, "%.1f MB", bytes / (1024.0 * 1024.0));
    return buf;
}

std::string fmt_date(double ts) {
    time_t t = static_cast<time_t>(ts);
    tm lt;
    localtime_r(&t, &lt);
    char buf[24];
    strftime(buf, sizeof buf, "%Y-%m-%d %H:%M", &lt);
    return buf;
}

// Breaks a line into pieces of at most `columns` characters, at spaces where
// it can. Never splits a UTF-8 character.
std::vector<std::string> wrap(const std::string& line, int columns) {
    std::vector<std::string> out;
    size_t start = 0;
    while (true) {
        size_t i = start, space = std::string::npos;
        int n = 0;
        while (i < line.size() && n < columns) {
            if (line[i] == ' ' && i > start) space = i;
            ++i;
            while (i < line.size() && (static_cast<unsigned char>(line[i]) & 0xC0) == 0x80) ++i;
            ++n;
        }
        if (i >= line.size()) {
            out.push_back(line.substr(start));
            return out;
        }
        if (line[i] == ' ') space = i;
        size_t end = space == std::string::npos ? i : space;
        out.push_back(line.substr(start, end - start));
        start = space == std::string::npos ? end : end + 1;
    }
}

class InfoScreen : public Screen {
public:
    InfoScreen(App& app, std::string path, int subsong, bool notes)
        : Screen(app), path_(std::move(path)), subsong_(subsong), notes_tab_(notes) {
        load();
    }

    void key(Btn b) override {
        int page = rows() - 1;
        switch (b) {
            case Btn::Left: case Btn::Right: notes_tab_ = !notes_tab_; top_ = 0; break;
            case Btn::Up: --top_; break;
            case Btn::Down: ++top_; break;
            case Btn::L1: top_ -= page; break;
            case Btn::R1: top_ += page; break;
            case Btn::B: case Btn::X: case Btn::HoldX: app.pop(); return;  // X opened it
            default: break;
        }
    }

    void draw(Gfx& g, double t) override {
        app.draw_header(g, basename_of(path_));
        // tabs
        const char* names[] = {"Info", "Artist notes"};
        for (int i = 0; i < 2; ++i) {
            bool on = (i == 1) == notes_tab_;
            int x = i * g.w() / 2, w = g.w() / 2;
            g.fill(x, kHeaderH, w, kTabH, on ? theme::PANEL_HI : theme::BG);
            if (on) g.fill(x, kHeaderH + kTabH - 2, w, 2, theme::ACCENT);
            g.text(x + w / 2, kHeaderH + 6, names[i], 16, on ? theme::TEXT : theme::TEXT_DIM, Align::Center, on);
        }
        if (notes_tab_ && !wrapped_) {
            layout_notes(g.mono_columns(kNoteSize, g.w() - 30));
            wrapped_ = true;
        }
        const std::vector<Line>& lines = notes_tab_ ? notes_ : facts_;
        int n = static_cast<int>(lines.size()), r = rows();
        top_ = std::max(0, std::min(top_, n - r));
        if (n == 0) draw_empty(g, kBodyY + 60, err_.empty() ? "This file has no notes in it" : err_);
        for (int i = top_, row = 0; i < n && row < r; ++i, ++row) {
            int y = kBodyY + row * row_h();
            const Line& l = lines[i];
            if (!notes_tab_) {
                if (row % 2) g.fill(0, y, g.w(), row_h(), theme::ROW_ALT);
                g.text(20, y + 5, l.label, 15, theme::TEXT_DIM);
                if (l.label == "Rating" && l.text.size() == 1) app.draw_stars(g, 170, y + 4, l.text[0] - '0', 16);
                else g.text_fit(170, y + 4, g.w() - 190, l.text, 16, theme::TEXT, t);
            } else if (!l.label.empty()) {
                g.text(15, y + 1, l.label, 14, theme::ACCENT, Align::Left, true);
            } else {
                g.mono_text(15, y + 1, l.text, kNoteSize, theme::TEXT);
            }
        }
        if (n > r) {
            ListView bar;
            bar.top = top_;
            bar.draw_scrollbar(g, kBodyY, r * row_h(), n, r);
        }
    }

    bool animated() const override { return true; }
    std::string hints() override { return "\xe2\x86\x90\xe2\x86\x92 Info / Artist notes   \xe2\x86\x91\xe2\x86\x93 Scroll   L1/R1 Page   B/X/HoldX Back"; }

private:
    struct Line {
        std::string label, text;
    };
    static const int kTabH = 30, kBodyY = kHeaderH + kTabH + 6, kNoteSize = 13;

    int row_h() const { return notes_tab_ ? 18 : 27; }
    int rows() const { return (kScreenH - kBodyY - kHintsH) / row_h(); }

    void fact(const std::string& label, const std::string& text) {
        if (!text.empty()) facts_.push_back({label, text});
    }

    static std::string loop_text(const Details& d) {
        if (d.loop_start >= 0 && d.loop_start <= 0.5) return "Back to the start";
        if (d.loop_start > 0) {
            std::string s = "Back to " + fmt_time(d.loop_start);
            if (d.loop_end > 0 && d.loop_end < d.duration - 0.5) s += ", from " + fmt_time(d.loop_end);
            return s;
        }
        if (d.family == Family::Sid) return "Not stored in SID files";
        if (d.family == Family::Mp3) return "";
        return "The file doesn't say";
    }

    void load() {
        long track = app.scanner().index_file(path_);
        M3u m3u = find_m3u(path_);
        std::string local = vfs_local(path_, &err_);
        bool ok = !local.empty() && read_details(local, subsong_ >= 0 || !track ? subsong_ : app.db().default_subsong(track), d_, err_, m3u);
        if (ok) {
            fact("Title", d_.title);
            fact("Artist", d_.author);
            fact(d_.system.empty() ? "Released" : "Copyright", d_.copyright);
            fact("System", d_.system);
            fact("Format", d_.format);
            fact("Made with", d_.made_with);
            fact("Last saved", d_.saved);
            fact("Channels", d_.channels ? std::to_string(d_.channels) : "");
            if (d_.subsong_count > 1)
                fact("Subsong", std::to_string(d_.subsong + 1) + " of " + std::to_string(d_.subsong_count));
            fact("Length", d_.duration > 0 ? fmt_time(d_.duration) : "");
            fact("Loops", loop_text(d_));
        } else if (!err_.empty()) {
            fact("Problem", err_);
        }
        FileFacts f;
        if (app.db().file_facts(path_, f)) {
            fact("File size", fmt_size(f.size));
            fact("File date", f.mtime > 0 ? fmt_date(f.mtime) : "");
            fact("Date added", f.added_at > 0 ? fmt_date(f.added_at) : "Before TrackerPals kept track of this");
        }
        // Plays: of this subsong, or of any subsong when the whole file is shown.
        std::vector<double> plays;
        int rating = 0;
        for (auto& r : app.db().subsongs_for_path(path_)) {
            if (subsong_ >= 0 && r.subsong != subsong_) continue;
            rating = std::max(rating, r.rating);
            for (double p : app.db().last_plays(r.id)) plays.push_back(p);
        }
        std::sort(plays.rbegin(), plays.rend());
        if (plays.size() > 10) plays.resize(10);
        std::string last = plays.empty() ? "Never" : fmt_date(plays[0]);
        if (!plays.empty()) {
            std::string ago = fmt_played(plays[0]);  // an old play gives the date again
            if (last.compare(0, ago.size(), ago) != 0) last += "  (" + ago + ")";
        }
        fact("Last played", last);
        for (size_t i = 1; i < plays.size(); ++i) facts_.push_back({i == 1 ? "Before that" : "", fmt_date(plays[i])});
        fact("Rating", rating ? std::to_string(rating) : "Not rated");  // a number is drawn as stars
        size_t slash = path_.find_last_of('/');
        fact("Folder", slash == std::string::npos ? "" : path_.substr(0, slash));
    }

    void layout_notes(int columns) {
        for (auto& s : d_.notes) {
            if (!notes_.empty()) notes_.push_back({"", ""});
            notes_.push_back({s.heading, ""});
            for (auto& line : s.lines)
                for (auto& piece : wrap(line, columns)) notes_.push_back({"", piece});
        }
    }

    std::string path_, err_;
    int subsong_;
    bool notes_tab_, wrapped_ = false;
    int top_ = 0;
    Details d_;
    std::vector<Line> facts_, notes_;
};

// ---- library and database ---------------------------------------------

class LibraryScreen : public Screen {
public:
    explicit LibraryScreen(App& app) : Screen(app) { refresh(); }

    struct Action {
        std::string label, detail;
        std::function<void()> run;
    };

    std::vector<Action> actions() {
        return {
            {"Rescan the library", "Index new files and mark gone ones as missing", [this] {
                 app.bg().request_rescan();
                 app.toast("Rescanning the library");
             }},
            {"Move missing files to the archive", "Keeps their ratings and history in archive.db", [this] {
                 if (counts_.missing == 0) {
                     app.toast("No missing files");
                     return;
                 }
                 app.confirm("Move " + std::to_string(counts_.missing) + " missing tunes to the archive?", [this] {
                     int kept = 0;
                     int moved = app.db().archive_missing(&kept);
                     std::string msg = "Moved " + std::to_string(moved) + " to the archive";
                     if (kept) msg += "; " + std::to_string(kept) + " kept for playlists or the queue";
                     app.toast(msg, 4);
                     refresh();
                 });
             }},
            {"Export paths of 4-5 star tunes", "One path per line", [this] { run_export(ExportKind::TopRated); }},
            {"Export all ratings", "Stars, path, subsong, title, format, status", [this] { run_export(ExportKind::Ratings); }},
            {"Export missing files", "Paths not on the card, archived included", [this] { run_export(ExportKind::Missing); }},
        };
    }

    void key(Btn b) override {
        auto acts = actions();
        int n = static_cast<int>(acts.size());
        if (list_.key(b, n, n)) return;
        if (b == Btn::B) app.pop();
        else if (b == Btn::A) acts[list_.sel].run();
    }

    void draw(Gfx& g, double now) override {
        app.draw_header(g, "Library and database");
        if (now - counted_at_ > 5 && !app.bg().busy()) refresh();
        std::string line = std::to_string(counts_.tracks) + " tunes indexed, " + std::to_string(counts_.missing) +
                           " missing from the card, " + std::to_string(counts_.archived) + " archived";
        g.text(20, kHeaderH + 10, line, 15, theme::TEXT_DIM);
        std::string st = app.bg().status();
        if (!st.empty()) g.text(20, kHeaderH + 30, st, 15, theme::ACCENT);
        auto acts = actions();
        int y = kHeaderH + 56;
        for (size_t i = 0; i < acts.size(); ++i) {
            bool sel = static_cast<int>(i) == list_.sel;
            if (sel) g.fill(0, y, g.w(), 52, theme::SELECTED);
            g.text(20, y + 5, acts[i].label, 18, sel ? theme::ACCENT : theme::TEXT);
            g.text(20, y + 29, acts[i].detail, 14, theme::TEXT_DIM);
            y += 56;
        }
        g.text(20, kScreenH - kHintsH - 26, "Exports go to TrackerPals/data/exports on the SD card.", 14, theme::TEXT_DIM);
    }

    std::string hints() override { return "A Choose   B Back"; }

private:
    void refresh() {
        counts_ = app.db().counts();
        counted_at_ = monotonic_seconds();
    }

    void run_export(ExportKind kind) {
        int count = 0;
        std::string err;
        std::string file = export_library(app.db(), kind, app.data_dir() + "/exports", &count, &err);
        if (file.empty()) app.toast("Export failed: " + err, 4);
        else app.toast("Wrote " + std::to_string(count) + " lines to " + basename_of(file), 4);
    }

    ListView list_;
    LibraryCounts counts_;
    double counted_at_ = 0;
};

}  // namespace

std::unique_ptr<Screen> make_info(App& app, const std::string& path, int subsong, bool notes) {
    return std::unique_ptr<Screen>(new InfoScreen(app, path, subsong, notes));
}
std::unique_ptr<Screen> make_library(App& app) { return std::unique_ptr<Screen>(new LibraryScreen(app)); }
std::unique_ptr<Screen> make_browser(App& app) { return std::unique_ptr<Screen>(new BrowserScreen(app)); }
std::unique_ptr<Screen> make_now_playing(App& app) { return std::unique_ptr<Screen>(new NowPlayingScreen(app)); }
std::unique_ptr<Screen> make_queue(App& app) { return std::unique_ptr<Screen>(new QueueScreen(app)); }
std::unique_ptr<Screen> make_playlists(App& app) { return std::unique_ptr<Screen>(new PlaylistsScreen(app, nullptr)); }
std::unique_ptr<Screen> make_pick_playlist(App& app, std::function<void(long)> on_pick) {
    return std::unique_ptr<Screen>(new PlaylistsScreen(app, std::move(on_pick)));
}
std::unique_ptr<Screen> make_settings(App& app) { return std::unique_ptr<Screen>(new SettingsScreen(app)); }
std::unique_ptr<Screen> make_menu(App& app, const std::string& title, std::vector<MenuItem> items) {
    return std::unique_ptr<Screen>(new MenuScreen(app, title, std::move(items)));
}

}  // namespace tp
