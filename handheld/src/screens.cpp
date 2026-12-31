#include "screens.h"
#include "keyboard.h"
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
const int kFoldW = 34;  // the column for [+] and [-]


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

    // Up/Down move, L1/R1 page. Returns true if it used the button. A held
    // Up/Down stops at the end; pressing it again there wraps around.
    bool key(Btn b, int n, int rows) {
        if (n <= 0) return false;
        if (b == Btn::Up) sel = sel > 0 ? sel - 1 : App::key_repeating() ? 0 : n - 1;
        else if (b == Btn::Down) sel = sel < n - 1 ? sel + 1 : App::key_repeating() ? n - 1 : 0;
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
    MenuScreen(App& app, std::string title, std::vector<MenuItem> items, MenuExtra extra)
        : Screen(app), title_(std::move(title)), items_(std::move(items)), extra_(std::move(extra)) {}

    bool overlay() const override { return true; }
    bool animated() const override { return true; }  // a long title scrolls
    bool wants_sticks() const override { return extra_.again != Btn::None; }

    void key(Btn b) override {
        int n = static_cast<int>(items_.size());
        if (wants_sticks()) {
            if (b == extra_.again) {  // the way that opened it runs the highlighted entry
                if (app.repeating()) return;  // still the push that opened it
                b = Btn::A;
            }
            if (b == Btn::LUp || b == Btn::RUp) b = Btn::Up;
            else if (b == Btn::LDown || b == Btn::RDown) b = Btn::Down;
            else if (b == Btn::LLeft || b == Btn::LRight) b = Btn::B;  // the other way closes it
            else if (b == Btn::LPress || b == Btn::RPress) b = Btn::A;
        }
        for (const auto& item : items_)
            if (item.key != Btn::None && item.key == b) {
                auto action = item.action;
                app.pop();
                if (action) action();
                return;
            }
        if (n && items_[list_.sel].change && (b == Btn::Left || b == Btn::Right || b == Btn::A)) {
            items_[list_.sel].change(b == Btn::Left ? -1 : b == Btn::Right ? 1 : 0);
            return;
        }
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
        int notice_h = extra_.notice.empty() ? 0 : 30;
        int h = 48 + n * row + 12 + notice_h;
        int x = (g.w() - w) / 2, y = std::max(10, (g.h() - h) / 2);
        g.fill(x, y, w, h, theme::PANEL);
        g.fill(x, y, w, 2, theme::ACCENT);
        g.text_fit(x + 16, y + 12, w - 32, title_, 18, theme::ACCENT, t - shown_, 1);
        for (int i = 0; i < n; ++i) {
            int ry = y + 48 + i * row;
            if (i == list_.sel) g.fill(x + 6, ry, w - 12, row - 2, theme::SELECTED);
            int room = w - 36;
            if (items_[i].value) {
                std::string v = "\xe2\x97\x80 " + items_[i].value() + " \xe2\x96\xb6";
                room -= 12 + g.text(x + w - 18, ry + (row - 22) / 2, v, 18, i == list_.sel ? theme::ACCENT : theme::TEXT_DIM, Align::Right);
            } else if (!items_[i].button.empty()) {
                std::string sign = App::button_sign(g, items_[i].button);
                int sx = x + w - 18, sy = ry + (row - 22) / 2;
                room -= 12 + (App::is_sign(sign) ? g.sign(sx, sy, sign, 18, theme::TEXT_DIM, Align::Right)
                                                 : g.text(sx, sy, sign, 18, theme::TEXT_DIM, Align::Right));
            }
            g.text_fit(x + 18, ry + (row - 22) / 2, room, items_[i].label, 18, i == list_.sel ? theme::TEXT : theme::TEXT_DIM);
        }
        if (notice_h) {
            int ny = y + 48 + n * row + 8;
            g.fill(x + 12, ny, w - 24, 1, theme::PANEL_HI);
            g.text_fit(x + 18, ny + 7, w - 36, extra_.notice, 14, theme::TEXT_DIM);
        }
    }

    std::string hints() override {
        if (!items_.empty() && items_[list_.sel].change) return "\xe2\x86\x94 Change   A Next   B Close";
        return "A Choose   B Close";
    }

private:
    std::string title_;
    std::vector<MenuItem> items_;
    MenuExtra extra_;
    ListView list_;
    double shown_ = -1;
};

// ---- asking for a name -------------------------------------------------

class TextEntryScreen : public Screen {
public:
    TextEntryScreen(App& app, std::string title, const std::string& text, std::function<void(const std::string&)> done)
        : Screen(app), title_(std::move(title)), done_(std::move(done)) {
        keyboard_.set_text(text);
    }

    bool animated() const override { return true; }  // the cursor blinks
    bool wants_sticks() const override { return true; }
    bool wants_hold(Btn b) const override { return b == Btn::Y || (b == Btn::A && keyboard_.on_shift()); }

    void key(Btn b) override {
        bool changed = false;
        if (b == Btn::B) {
            if (keyboard_.text().empty()) app.pop();
            else keyboard_.erase();
        } else if (b == Btn::HoldY) {  // give up, after asking
            App* a = &app;
            app.confirm("Cancel without saving?", [a] { a->pop(); });
        } else if (b == Btn::Y || b == Btn::LPress) {
            std::string text = keyboard_.text();
            while (!text.empty() && text.back() == ' ') text.pop_back();
            if (text.empty()) {
                app.toast("Type a name first");
                return;
            }
            auto done = done_;
            app.pop();
            if (done) done(text);
        } else {
            keyboard_.key(b, changed);
        }
    }

    void draw(Gfx& g, double t) override {
        app.draw_header(g, title_);
        int y = kHeaderH + 60;
        g.fill(20, y, g.w() - 40, 44, theme::PANEL_HI);
        keyboard_.draw_text(g, 32, y + 10, 20, theme::TEXT, t);
        keyboard_.draw(g, g.h() - kHintsH - keyboard_.height());
    }

    std::string hints() override {
        return std::string(keyboard_.on_shift() ? "A Shift   HoldA Caps lock" : "A Type") + "   R Key   L2/R2 Cursor   Y Done   HoldY Cancel   B " +
               std::string(keyboard_.text().empty() ? "Cancel" : "Delete");
    }

private:
    std::string title_;
    std::function<void(const std::string&)> done_;
    Keyboard keyboard_{false, 40};
};

}  // namespace

// ---- the left stick's menus --------------------------------------------

void add_to_playlist_menu(App& app, TuneMaker tunes, std::function<void()> done, MenuExtra extra) {
    auto add = [&app, tunes, done](long pid, const std::string& name) {
        int left_out = 0;
        auto items = tunes(left_out);
        if (items.empty()) {
            app.toast(left_out ? "Still indexing. Try again in a moment" : "Nothing playable there");
            return;
        }
        app.db().add_playlist_entries(pid, items);
        app.toast("Added " + App::tunes_text(items.size(), left_out) + " to " + name);
        if (done) done();
    };
    std::vector<MenuItem> items;
    for (auto& pl : app.db().playlists()) {
        long id = pl.id;
        std::string name = pl.name;
        items.push_back({name, [add, id, name] { add(id, name); }});
    }
    items.push_back({"New playlist...", [&app, add] {
        app.push(make_text_entry(app, "Name the new playlist", app.db().next_playlist_name(), [&app, add](const std::string& name) {
            add(app.db().create_playlist(name), name);
        }));
    }});
    // Left (the way that opens it from a list) adds, right closes.
    extra.again = Btn::LLeft;
    extra.notice = "\u25C1\u24C1 Add   \u24C1\u25B7 Close";
    app.menu("Add to playlist", items, std::move(extra));
}

void add_to_queue_menu(App& app, TuneMaker tunes, std::function<void()> done, MenuExtra extra) {
    enum class How { Now, Next, Last };
    auto add = [&app, tunes, done](How how) {
        int left_out = 0;
        auto items = tunes(left_out);
        if (items.empty()) {
            app.toast(left_out ? "Still indexing. Try again in a moment" : "Nothing playable there");
            return;
        }
        if (how == How::Now) {
            if (done) done();
            if (app.player().play_items(items)) app.show_now_playing();
            else app.toast("Hidden files aren't played");
            return;
        }
        size_t added = app.player().add_to_queue(items, how == How::Next ? Player::Where::Next : Player::Where::Last);
        if (!added) {
            app.toast("Hidden files aren't queued");
            return;
        }
        std::string n = App::tunes_text(added, left_out);
        app.toast(how == How::Next ? n + " up next" : "Added " + n + " to the queue");
        if (done) done();
    };
    // Right (the way that opens it from a list) adds, left closes.
    extra.again = Btn::LRight;
    extra.notice = "\u25C1\u24C1 Close   \u24C1\u25B7 Add";
    app.menu("Add to queue",
             {{"Play now", [add] { add(How::Now); }}, {"Play next", [add] { add(How::Next); }}, {"Play last", [add] { add(How::Last); }}},
             std::move(extra));
}

namespace {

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
    bool wants_sticks() const override { return true; }

    void on_show() override { refresh(); }

    bool wants_hold(Btn b) const override {
        if (b == Btn::Y) return selecting_;
        return b == Btn::X && list_.sel < static_cast<int>(items_.size());  // folders too: folder Info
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

    // Every file under a folder, in the order the file manager lists them.
    std::vector<std::string> files_in_order(const std::string& folder) {
        std::vector<std::string> out;
        for (auto& it : list_folder(folder, app.db(), sort_)) {
            if (it.kind == ItemKind::Dir) {
                auto inner = files_in_order(it.path);
                out.insert(out.end(), inner.begin(), inner.end());
            } else if (it.kind == ItemKind::File) {
                out.push_back(it.path);
            }
        }
        return out;
    }

    // Tunes for a list of files, folders and subsongs, in the order the file
    // manager shows them. A folder, or a file with several subsongs, becomes a
    // group (numbered here; the queue or playlist renumbers it).
    std::vector<QueueItem> tunes_for(std::vector<std::pair<std::string, int>> keys, int& left_out) {
        left_out = 0;
        std::map<std::string, std::map<std::string, size_t>> places;  // folder -> path -> place in its listing
        auto place = [&](const std::string& path) {
            std::string dir = path.substr(0, path.find_last_of('/'));
            auto it = places.find(dir);
            if (it == places.end()) {
                std::map<std::string, size_t> where;
                auto listed = list_folder(dir, app.db(), sort_);
                for (size_t i = 0; i < listed.size(); ++i) where[listed[i].path] = i;
                it = places.emplace(dir, where).first;
            }
            auto p = it->second.find(path);
            return std::make_pair(dir, p == it->second.end() ? size_t(-1) : p->second);
        };
        std::stable_sort(keys.begin(), keys.end(), [&](const std::pair<std::string, int>& a, const std::pair<std::string, int>& b) {
            auto pa = place(a.first), pb = place(b.first);
            if (pa != pb) return pa < pb;
            return a.second < b.second;
        });
        std::vector<QueueItem> out;
        long group = 0;
        auto add_group = [&](const std::vector<long>& ids, const std::string& source) {
            ++group;
            for (long id : ids) {
                QueueItem q;
                q.id = id;
                if (ids.size() > 1) {
                    q.group = group;
                    q.folder = source;
                }
                out.push_back(q);
            }
        };
        for (size_t i = 0; i < keys.size(); ++i) {
            const std::string& path = keys[i].first;
            if (vfs_is_dir(path)) {
                int left = 0;
                auto items = app.player().folder_items(path, files_in_order(path), &left);
                left_out += left;
                ++group;
                for (auto& q : items) {
                    q.group = group;
                    out.push_back(q);
                }
            } else if (keys[i].second < 0) {
                add_group(app.player().ids_for({keys[i]}), path);
            } else {  // ticked subsongs of one file stay together
                std::vector<std::pair<std::string, int>> run = {keys[i]};
                while (i + 1 < keys.size() && keys[i + 1].first == path && keys[i + 1].second >= 0) run.push_back(keys[++i]);
                add_group(app.player().ids_for(run), path);
            }
        }
        return out;
    }

    std::vector<QueueItem> selected_items(int& left_out) {
        return tunes_for(std::vector<std::pair<std::string, int>>(ticked_.begin(), ticked_.end()), left_out);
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

    // What the left stick's menus add: the ticked tunes, or else the highlighted row.
    TuneMaker stick_tunes() {
        std::vector<std::pair<std::string, int>> keys(ticked_.begin(), ticked_.end());
        if (keys.empty()) {
            Item* it = current();
            if (!it || it->kind == ItemKind::Root) return nullptr;
            keys.push_back(it->kind == ItemKind::Subsong ? it->key() : std::make_pair(it->path, -1));
        }
        return [this, keys](int& left_out) { return tunes_for(keys, left_out); };
    }

    void stick_menu(bool left) {
        TuneMaker tunes = stick_tunes();
        if (!tunes) return;
        MenuExtra extra;
        auto done = [this] {
            ticked_.clear();
            selecting_ = false;
        };
        if (left) add_to_playlist_menu(app, tunes, done, extra);
        else add_to_queue_menu(app, tunes, done, extra);
    }

    void selection_menu() {
        std::string n = std::to_string(ticked_.size()) + " ticked";
        app.menu(n, {
            {"Add to queue...", [this] { stick_menu(false); }},
            {"Add to playlist...", [this] { stick_menu(true); }},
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
        if (it && (it->kind == ItemKind::File || it->kind == ItemKind::Subsong))
            items.push_back({it->hidden ? "Unhide" : "Hide", [this, path = it->path, hide = !it->hidden] { app.set_hidden(path, hide); }});
        items.push_back({"Screen off", [this] { app.screen_off(); }});
        items.push_back({"Library and database", [this] { app.push(make_library(app)); }});
        items.push_back({"Settings", [this] { app.push(make_settings(app)); }, "X", nullptr, nullptr, Btn::X});
        items.push_back({"Quit", [this] { app.confirm("Quit TrackerPals? The music stops.", [this] { app.quit(); }); }});
        app.menu("TrackerPals", items);
    }

    void show_info() {
        Item* it = current();
        if (it && is_folder(*it)) app.push(make_folder_info(app, it->path));
        else if (it && (it->kind == ItemKind::File || it->kind == ItemKind::Subsong))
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
        switch (b) {
            case Btn::LUp: case Btn::RUp: b = Btn::Up; break;
            case Btn::LDown: case Btn::RDown: b = Btn::Down; break;
            case Btn::LLeft: case Btn::LRight:
                if (!app.repeating()) stick_menu(b == Btn::LLeft);
                return;
            case Btn::LPress: case Btn::RPress: case Btn::RLeft: case Btn::RRight: return;
            default: break;
        }
        if (!app.y_down()) ranging_ = false;
        if ((b == Btn::Up || b == Btn::Down) && selecting_ && app.y_down() && n) {
            range(b);
            return;
        }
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
            case Btn::R2: cycle_sort(); break;
            case Btn::L2: cycle_show(); break;
            case Btn::HoldX: show_info(); break;
            default: break;
        }
        remember();
    }

    static std::pair<std::string, int> tick_key(const Item& it) {
        return it.kind == ItemKind::Subsong ? it.key() : std::make_pair(it.path, -1);
    }

    void tick(const Item& it) {
        auto k = tick_key(it);
        if (ticked_.count(k)) ticked_.erase(k);
        else ticked_.insert(k);
        if (ticked_.empty()) selecting_ = false;
    }

    // Y held and the D-pad: ticks every row from where it started to here.
    void range(Btn b) {
        if (!ranging_) {
            ranging_ = true;
            anchor_ = list_.sel;
            before_range_ = ticked_;
        }
        app.cancel_hold();
        int n = static_cast<int>(items_.size());
        list_.sel = std::max(0, std::min(n - 1, list_.sel + (b == Btn::Up ? -1 : 1)));
        list_.clamp(n, rows());
        scroll_start_ = -1;
        ticked_ = before_range_;
        for (int r = std::min(anchor_, list_.sel); r <= std::max(anchor_, list_.sel); ++r)
            if (items_[static_cast<size_t>(r)].kind != ItemKind::Root) ticked_.insert(tick_key(items_[static_cast<size_t>(r)]));
        remember();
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
        // A column for [+] and [-], so every type label lines up.
        if (it.kind == ItemKind::File && it.subsong_count > 1)
            g.text(x, y + 10, it.expanded ? "[-]" : "[+]", 14, sel ? theme::TEXT : theme::TEXT_DIM);
        x += kFoldW;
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
            std::string pill = std::to_string(it.subsong_count);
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
            right += "R2 Sort: " + std::string(sort_label(sort_));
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
        // The top line shows the filter once it is not the usual one.
        std::string filter = current_show() == Show::Chip ? "L2 Filter   " : "";
        if (selecting_) return "X Tick   Y Actions   LRL Add   " + filter;
        Item* it = current();
        std::string extra;
        if (it && (it->kind == ItemKind::Subsong || it->expanded)) extra = "\xe2\x86\x90 Collapse   ";
        else if (it && it->kind == ItemKind::File && it->subsong_count > 1) extra = "\xe2\x86\x92 Expand   ";
        std::string info = it && !is_folder(*it) ? "HoldX Info   " : "";
        return extra + "X Tick   " + info + "Y Menu   LRL Add   " + filter + "FN1 Queue (hold for Playlist)   FN2 Search";
    }

private:
    std::string folder_;
    std::vector<Item> items_;
    ListView list_;
    Sort sort_ = Sort::AZ;
    std::set<std::string> expanded_;
    std::set<std::pair<std::string, int>> ticked_;
    bool selecting_ = false;
    bool ranging_ = false;
    int anchor_ = 0;
    std::set<std::pair<std::string, int>> before_range_;
    std::map<std::string, int> sel_memory_;
    double scroll_start_ = -1;
};

// ---- Now Playing -------------------------------------------------------

class NowPlayingScreen : public Screen {
public:
    explicit NowPlayingScreen(App& app) : Screen(app) {}
    bool animated() const override { return true; }
    bool is_now_playing() const override { return true; }
    bool wants_sticks() const override { return true; }

    int lanes_per_page(int channels) const {
        (void)channels;
        return 8;
    }

    void key(Btn b) override {
        Player& p = app.player();
        follow_tune();
        switch (b) {
            case Btn::LPress:
                if (!view_ && !has_pattern_) {
                    app.toast("The tracker view works with tracker modules only");
                    return;
                }
                view_ = !view_;
                return;
            case Btn::HoldPressL:  // back to the view that fits the most channels
                view_ = false;
                slots_ = -1;
                first_ = 0;
                return;
            case Btn::HoldPressR:  // the tune's own speed again, scrubber off
                scrub_ = false;
                if (tempo_ != 1.0) {
                    tempo_ = 1.0;
                    p.set_tempo_factor(1.0);
                }
                return;
            case Btn::RPress:
                if (!p.current()) return;
                if (!scrub_ && !p.current()->song->can_scrub()) {
                    app.toast("The scrubber works with tracker modules only");
                    return;
                }
                scrub_ = !scrub_;
                return;
            case Btn::RUp: case Btn::RDown:
                if (scrub_ && p.step_rows(b == Btn::RUp ? -1 : 1)) last_step_ = monotonic_seconds();
                return;
            case Btn::RLeft: case Btn::RRight:
                if (scrub_) {
                    // One BPM at a time, as a share of the tempo the tune sets now,
                    // so the tune's own tempo changes still come through.
                    double base = p.tempo_bpm();
                    if (base <= 0) return;
                    double bpm = std::lround(base * tempo_) + (b == Btn::RLeft ? -1 : 1);
                    tempo_ = std::max(0.25, std::min(4.0, bpm / base));
                    p.set_tempo_factor(tempo_);
                }
                return;
            case Btn::LUp: case Btn::LDown:
                if (view_) {
                    // Up zooms in (2 channels fewer, wider), down zooms out, from 2
                    // to the most the tune fills.
                    int most = max_slots(), n = slots_ < 0 ? default_slots() : slots_;
                    n = std::max(2, std::min(most, n + (b == Btn::LUp ? -2 : 2)));
                    slots_ = n;
                    first_ = std::max(0, std::min(first_, channels_ - n));
                    return;
                }
                return;  // the stars change with the D-pad only
            case Btn::LLeft: case Btn::LRight:
                if (view_) {  // one channel at a time
                    int n = slots_ < 0 ? default_slots() : slots_;
                    first_ = std::max(0, std::min(channels_ - n, first_ + (b == Btn::LRight ? 1 : -1)));
                }
                return;
            default: break;
        }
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
                if (app.repeating()) break;  // a held L1 or R1 skips once
                if (!app.skip(b)) app.toast("End of the queue");
                break;
            case Btn::X: show_info(true); break;
            case Btn::Y: menu(); break;
            case Btn::HoldX: show_info(false); break;
            default: break;
        }
    }
    bool wants_hold(Btn b) const override {
        return app.player().has_current() && (b == Btn::X || b == Btn::LPress || b == Btn::RPress);
    }

    // Lanes on the screen by default: every channel up to 16, in pairs, so 7
    // channels get 8 lanes with the last one empty.
    int default_slots() const { return std::max(2, std::min(16, (channels_ + 1) / 2 * 2)); }
    // Zoomed out as far as it goes: every channel up to 36. Past about 30 lanes
    // the notes no longer fit, and the lanes show only how loud each channel is.
    int max_slots() const { return std::max(2, std::min(36, (channels_ + 1) / 2 * 2)); }
    int lanes() const { return has_pattern_ ? (slots_ < 0 ? default_slots() : slots_) : std::min(channels_, 8); }
    bool more_channels() const { return channels_ > lanes(); }
    // A new tune starts at its own speed, with its instruments unknown.
    void follow_tune() {
        const NowPlaying* now = app.player().current();
        long id = now ? now->subsong_id : 0;
        std::string path = now ? now->path : "";
        if (path == tune_path_ && id == tune_id_) return;
        tune_path_ = path;
        tune_id_ = id;
        tempo_ = 1.0;
        scrubbed_ = false;
        held_ = Snapshot();
        first_ = 0;
        if (!app.setting_int("keep_view", 0)) slots_ = -1;  // the default lanes
        // Tracker view and scrubber off for the new tune, unless Settings say
        // to keep them on.
        if (!app.setting_int("keep_modes", 0)) view_ = scrub_ = false;
        names_.clear();
        scopes_.clear();
        if (scrub_ && (!now || !now->song->can_scrub())) scrub_ = false;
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
        items.push_back({"Visualizer", [this] { app.push(make_visualizer(app)); }, "Y", nullptr, nullptr, Btn::Y});
        if (p.shuffling()) items.push_back({"Stop random play", [this] { app.player().stop_shuffle(); }});
        if (p.current() && p.current()->subsong_id) {
            long id = p.current()->subsong_id;
            TuneMaker tunes = [id](int& left_out) {
                left_out = 0;
                QueueItem q;
                q.id = id;
                return std::vector<QueueItem>{q};
            };
            items.push_back({"Add to playlist...", [this, tunes] { add_to_playlist_menu(app, tunes, nullptr, MenuExtra()); }});
            items.push_back({"Add to queue...", [this, tunes] { add_to_queue_menu(app, tunes, nullptr, MenuExtra()); }});
            items.push_back({"Clear rating", [this] { app.player().set_rating(0); }});
        }
        if (p.loop_plays() > 0) {
            // None = the looped part plays once; 1x to 5x = it comes round again that often.
            auto value = [this] {
                int loops = app.player().loop_plays() - 1;
                return loops <= 0 ? std::string("no loop") : std::to_string(loops) + "x";
            };
            auto change = [this](int step) {
                int loops = app.player().loop_plays() - 1;
                loops = step ? std::max(0, std::min(5, loops + step)) : (loops + 1) % 6;  // A wraps around
                app.player().set_loop_plays(loops + 1);
            };
            items.push_back({"Section loops for", nullptr, "", value, change});
        }
        if (p.current()) {
            bool hidden = app.db().is_hidden(p.current()->path);
            items.push_back({hidden ? "Unhide" : "Hide and play next", [this, path = p.current()->path, hidden] { app.set_hidden(path, !hidden); }});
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
        follow_tune();
        std::string right = p.shuffling() ? "Random: " + basename_of(p.shuffle_folder()) : "";
        // Orange while the stick changes it, the clock's colour while it is
        // changed but the stick is back to normal.
        std::vector<std::pair<std::string, Color>> badges;
        double base = now ? p.tempo_bpm() : 0;
        // The tune's tempo; once the scrubber has been on for this tune, the
        // tempo playing and the tune's own.
        if (scrub_) scrubbed_ = true;
        if (base > 0)
            badges.push_back({(scrubbed_ ? std::to_string(std::lround(base * tempo_)) + "/" : "") + std::to_string(std::lround(base)) + " bpm",
                              scrub_ ? theme::ACCENT : theme::TEXT_DIM});
        // The lanes on the screen ("8-Ch" for 7 channels in 8 lanes): orange while
        // the stick changes them, grey once the view differs from the default.
        if (view_ || slots_ >= 0 || first_ > 0)
            badges.push_back({std::to_string(lanes()) + "-Ch", view_ ? theme::ACCENT : theme::TEXT_DIM});
        app.draw_header(g, "Now Playing", right, false, badges);
        if (!now) {
            draw_empty(g, kHeaderH + 80, "Nothing playing");
            return;
        }
        // The stick let go (it repeats every 70 ms while held): play on.
        if (last_step_ > 0 && (!scrub_ || monotonic_seconds() - last_step_ > 0.45)) {
            p.end_scrub_step();
            last_step_ = 0;
        }
        Snapshot snap;
        bool has = p.snapshot(snap);
        // A scrubber step throws away what was about to be heard: until the new
        // rows come, keep showing the last ones instead of an empty view.
        if (has) held_ = snap;
        else if (scrub_ && held_.has_pattern) snap = held_, has = true;
        const Song& song = *now->song;

        // title block
        int y = kHeaderH + 6;
        int sub_w = 0;
        if (song.subsong_count > 1) {
            std::string s = "\xe2\x97\x80 " + std::to_string(now->subsong + 1) + "/" + std::to_string(song.subsong_count) + " \xe2\x96\xb6";
            sub_w = g.text_width(s, 16) + 12;
            g.text(g.w() - 10, y + 4, s, 16, theme::TEXT_DIM, Align::Right);
        }
        channels_ = std::max(1, static_cast<int>(song.channel_names.size()));
        has_pattern_ = has && snap.has_pattern;
        if (more_channels()) {  // which channels show, left of the subsong
            first_ = std::max(0, std::min(first_, channels_ - lanes()));
            std::string s = "(Ch " + std::to_string(first_ + 1) + "-" + std::to_string(std::min(channels_, first_ + lanes())) + " / " +
                            std::to_string(channels_) + ")";
            sub_w += g.text_width(s, 16) + 12;
            g.text(g.w() - sub_w + 2, y + 4, s, 16, theme::TEXT_DIM);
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
        bool pattern = snap && snap->has_pattern;
        bool notes = snap && snap->has_notes;
        int mono = pattern && lanes() > 16 ? 11 : 13;  // smaller notes when zoomed out past 16
        g.mono(0, -100, "0", mono, theme::TEXT);  // make sure the glyph width is known
        int cw = g.mono_width(mono);
        // The lanes: every channel up to 16 for modules (or what the tracker
        // view zoomed to), empty lanes on the right; up to 8 otherwise.
        channels_ = nch;
        has_pattern_ = pattern;
        int slots = lanes();
        first_ = std::max(0, std::min(first_, nch - slots));
        int first = first_;
        int shown = std::min(slots, nch - first);
        int lane_w = w / std::max(1, slots);
        int header_h = 18, row_h = 15;
        int body_y = y0 + header_h, body_h = h - header_h;
        int centre_y = body_y + body_h / 2 - row_h / 2;
        // A view zoomed to 8 lanes or fewer: two rows of instrument names on top
        // and two of each channel's loudness at the bottom. The current row stays put.
        bool extras = pattern && slots_ >= 0 && slots <= 8;
        int extra_h = extras ? 2 * row_h : 0;
        int rows_y = body_y + extra_h, rows_h = body_h - 2 * extra_h;
        g.fill(x0, centre_y, w, row_h, theme::CURRENT_ROW);
        double clock = monotonic_seconds();
        if (extras) {
            if (names_.size() != static_cast<size_t>(nch)) names_.assign(static_cast<size_t>(nch), Named());
            if (scopes_.size() != static_cast<size_t>(nch)) scopes_.assign(static_cast<size_t>(nch), {});
            if (!extras_shown_ || slots != extras_slots_)  // names just got room: wait before scrolling them
                for (auto& n : names_) n.since = clock;
            const NowPlaying* now = app.player().current();
            const PatternWindow& pw = snap->pattern;
            for (int ch = first; ch < first + shown; ++ch) {
                // The instrument of the latest row up to now that names one.
                for (int i = std::min(static_cast<int>(pw.rows.size()) - 1, pw.current_row - pw.first_row); i >= 0; --i) {
                    if (ch >= static_cast<int>(pw.rows[i].size())) break;
                    std::string name = now ? now->song->instrument_name(pw.rows[i][ch]) : "";
                    if (!name.empty()) {
                        if (name != names_[ch].name) names_[ch] = {name, clock};
                        break;
                    }
                }
                float level = ch < static_cast<int>(snap->levels.size()) ? snap->levels[ch] : 0;
                auto& sc = scopes_[ch];
                sc.push_back(level);
                while (sc.size() > 60) sc.pop_front();
            }
        }
        extras_shown_ = extras;
        extras_slots_ = slots;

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
            // The loudness bar stays between the instrument names and the scopes.
            // Not while scrubbing: each step starts the sound afresh, and the bars
            // would flash.
            if (scrub_) level = 0;
            int bar_h = static_cast<int>(rows_h * std::max(0.0f, std::min(1.0f, level)));
            if (bar_h > 0) g.blend(lx + 3, rows_y + rows_h - bar_h, lane_w - 6, bar_h, level > 0.9f ? theme::METER_HOT : theme::METER, 55);
            if (col) g.vline(lx, y0, h, theme::PANEL_HI);
            std::string label = names[ch].substr(0, static_cast<size_t>(std::max(1, lane_w / 8)));
            g.text(lx + lane_w / 2, y0 + 1, label, 12, theme::TEXT_DIM, Align::Center);
            int chars = std::max(3, (lane_w - 6) / std::max(1, cw));
            bool room_for_notes = lane_w - 6 >= 3 * cw;
            if (extras) {
                // Left aligned; a name too long for the lane scrolls round and
                // round, 3 spaces apart, after 2.5 seconds.
                const Named& nm = names_[ch];
                int room = lane_w - 8, tw = g.text_width(nm.name, 12);
                g.clip(lx + 4, body_y, room, extra_h);
                if (tw <= room || clock - nm.since < 2.5) {
                    g.text(lx + 4, body_y + 6, nm.name, 12, theme::TEXT_DIM);
                } else {
                    int period = tw + g.text_width("   ", 12);
                    int off = static_cast<int>((clock - nm.since - 2.5) * 40) % period;
                    g.text(lx + 4 - off, body_y + 6, nm.name, 12, theme::TEXT_DIM);
                    g.text(lx + 4 - off + period, body_y + 6, nm.name, 12, theme::TEXT_DIM);
                }
                g.unclip();
                // Recent loudness, mirrored around a line, newest on the right.
                const auto& sc = scopes_[ch];
                int sy = body_y + body_h - extra_h, mid = sy + extra_h / 2, n = static_cast<int>(sc.size());
                for (int i = 0; i < n; ++i) {
                    int xx = lx + 3 + (lane_w - 6) * (60 - n + i) / 60;
                    int half = std::max(1, static_cast<int>(sc[static_cast<size_t>(i)] * (extra_h / 2 - 2)));
                    g.vline(xx, mid - half, 2 * half, theme::GOOD);
                }
            }
            g.clip(lx + 1, rows_y, lane_w - 2, rows_h);
            if (!room_for_notes) {
                // bars only
            } else if (pattern) {
                const PatternWindow& pw = snap->pattern;
                for (size_t i = 0; i < pw.rows.size(); ++i) {
                    int r = pw.first_row + static_cast<int>(i);
                    int yy = centre_y + (r - pw.current_row) * row_h;
                    if (yy < rows_y - row_h || yy > rows_y + rows_h) continue;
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
    }

    std::string hints() override {
        if (view_) return "UDL Zoom   LRL Channels   PressL Done   Hold \U0001F15B Reset";
        if (scrub_) return "UDR Row   LRR BPM   PressR Done   Hold \U0001F161 Reset";
        return std::string("\xe2\x86\x91\xe2\x86\x93 Rate   \xe2\x86\x90\xe2\x86\x92 Seek   L1/R1 Track   ") +
               (app.player().has_subsongs() ? "L2/R2 Subsong   " : "") +
               (app.player().has_current() ? "X Notes   HoldX Info   " : "") + "Y Menu   PressL View   PressR Scrub";
    }

private:
    struct Named {
        std::string name;
        double since = 0;  // shown from then
    };
    bool view_ = false;     // the left stick changes the channel view
    bool scrub_ = false;    // the right stick steps rows and changes the speed
    int slots_ = -1;        // lanes on the screen, 2 to 36; -1: the default, up to 16
    int first_ = 0;         // the first channel shown
    int channels_ = 1;
    bool has_pattern_ = false;
    bool extras_shown_ = false;
    int extras_slots_ = 0;
    double tempo_ = 1.0;
    bool scrubbed_ = false;  // the scrubber has been on for this tune
    Snapshot held_;          // the last picture of the tune, for scrubber steps
    double last_step_ = 0;   // when the scrubber last stepped a row; 0: not holding
    std::string tune_path_;
    long tune_id_ = -1;
    std::vector<Named> names_;                  // per channel: the last instrument named
    std::vector<std::deque<float>> scopes_;     // per channel: recent loudness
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

    const Described& described(long id) {
        auto it = cache_.find(id);
        if (it == cache_.end()) {
            Described d;
            app.db().describe(id, d);
            it = cache_.emplace(id, d).first;
        }
        return it->second;
    }

    // `played`: the queue is past it. `off`: turned off, so its name is in italics as well.
    void draw_tune(Gfx& g, long id, int y, bool sel, bool playing, int indent, double t, bool played = false, bool off = false) {
        const Described& dd = described(id);
        bool missing = dd.path.empty();
        played = played || off;
        if (playing) draw_marker(g, y);
        int x = 8 + kFoldW + indent;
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
        g.text_fit(x, y + 8, right - x, dd.title, 18, c, sel ? t - t0(t) : -1, off ? 2 : 0);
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

// The queue and the tunes of a playlist. Tunes added together, from a folder,
// a file's subsongs or a playlist, show as one row that folds open. X ticks,
// and with Y held the D-pad ticks a range. Tunes can be turned off: they stay,
// grey, but are not played.
class BlockListScreen : public TuneListScreen {
public:
    using TuneListScreen::TuneListScreen;

    struct Row {
        int first = 0;        // index in the list
        int end = 0;          // index after its last tune
        int count = 1;        // tunes shown, for a group
        bool folder = false;  // the group's own row
        bool inside = false;  // a tune of an open group
    };

    bool wants_sticks() const override { return true; }
    bool wants_hold(Btn b) const override {
        return !rows_.empty() && ((b == Btn::Y && editable()) || b == Btn::X);
    }

    void on_show() override {
        size_t before = items_.size();
        items_ = load();
        if (items_.size() != before) ticked_.clear();  // a closed menu keeps them, a changed list doesn't
        hidden_.clear();
        if (!shows_hidden())
            for (auto& q : items_)
                if (app.db().is_hidden(q.id)) hidden_.insert(q.id);
        cache_.clear();
        build();
    }

    void key(Btn b) override {
        if (!app.y_down()) ranging_ = false;
        switch (b) {
            case Btn::LUp: case Btn::RUp: b = Btn::Up; break;
            case Btn::LDown: case Btn::RDown: b = Btn::Down; break;
            case Btn::LLeft: case Btn::LRight:
                if (!app.repeating()) stick_menu(b == Btn::LLeft);
                return;
            case Btn::LPress: case Btn::RPress: case Btn::RLeft: case Btn::RRight: return;
            default: break;
        }
        int n = static_cast<int>(rows_.size());
        if ((b == Btn::Up || b == Btn::Down) && ticking() && app.y_down() && n) {
            range(b);
            return;
        }
        if (list_.key(b, n, rows())) return;
        if (b == Btn::B) {
            if (ticking()) ticked_.clear();
            else app.pop();
            return;
        }
        if (!n) return;
        list_.clamp(n, rows());
        const Row row = rows_[list_.sel];
        switch (b) {
            case Btn::A:
                if (ticking()) tick(row);
                else play_from(row.first);
                break;
            case Btn::Right:
                if (row.folder) open_group(row);
                break;
            case Btn::Left:
                if (items_[row.first].group) {
                    open_.erase(run_key(row.first));
                    build();
                    select(row.first);
                }
                break;
            case Btn::X:
                if (editable()) tick(row);
                break;
            case Btn::HoldX: show_info(row); break;
            case Btn::Y:
                if (!editable()) break;
                if (ticking()) actions_menu();
                else if (is_queue()) row_menu(row);
                else remove(indices(row), row.folder ? source_name(items_[row.first].folder) : "");
                break;
            case Btn::HoldY:
                // The queue: hold Y takes the row out (never the file off the card).
                if (editable() && !ticking() && is_queue())
                    remove(indices(row), row.folder ? source_name(items_[row.first].folder) : "");
                else if (editable() && !ticking()) clear_all();
                break;
            case Btn::L2: case Btn::R2:
                if (editable() && ticking()) {
                    set_off(ticked_, b == Btn::L2 ? 1 : 0);
                    ticked_.clear();
                } else if (b == Btn::R2) {
                    sort_block();  // inside an open group
                }
                break;
            default: break;
        }
    }

    // Info for a tune, or for the file whose subsongs a group holds.
    void show_info(const Row& row) {
        const Described& d = described(items_[row.first].id);
        if (d.path.empty()) return;
        bool song = row.folder && is_playable(items_[row.first].folder);
        if (row.folder && !song) {  // a folder's group: the folder
            const std::string& source = items_[row.first].folder;
            if (!source.empty() && source.rfind(kPlaylistSource, 0) != 0)
                app.push(make_folder_info(app, source));
            return;
        }
        app.push(make_info(app, d.path, song ? -1 : d.subsong, false));
    }

    // What the stick's menus and the actions take: copies of the ticked tunes,
    // or of the highlighted row, with their groups.
    std::vector<QueueItem> chosen() {
        std::vector<int> which;
        if (ticking()) which = indices(ticked_);
        else if (list_.sel < static_cast<int>(rows_.size())) which = indices(rows_[list_.sel]);
        std::vector<QueueItem> out;
        for (int i : which) {
            QueueItem q = items_[i];
            q.off = false;
            q.sort = 0;
            out.push_back(q);
        }
        return out;
    }

    void stick_menu(bool left) {
        if (rows_.empty()) return;
        auto items = chosen();
        TuneMaker tunes = [items](int& left_out) { left_out = 0; return items; };
        MenuExtra extra;
        auto done = [this] { ticked_.clear(); };
        if (left) add_to_playlist_menu(app, tunes, done, extra);
        else add_to_queue_menu(app, tunes, done, extra);
    }

    // The queue's Y menu, for the highlighted row.
    void row_menu(const Row& row) {
        std::vector<MenuItem> items;
        const Described& d = described(items_[row.first].id);
        std::string path = row.folder && is_playable(items_[row.first].folder) ? items_[row.first].folder : d.path;
        if (!path.empty()) {
            items.push_back({"Locate in file manager", [this, path] { app.locate(path); }});
            if (!row.folder) items.push_back({"Hide", [this, path] { app.set_hidden(path, true); cache_.clear(); }});
        }
        items.push_back({clear_label(), [this] { clear_all(); }});
        app.menu("Queue", items);
    }

    // Y with tunes ticked. The menu's entries keep their own copy of the
    // ticks: closing the menu shows this screen again, which reloads it.
    void actions_menu() {
        std::string title = std::to_string(ticked_.size()) + " ticked";
        std::set<int> t = ticked_;
        auto items_for = [this, t](bool left) {
            ticked_ = t;
            stick_menu(left);
        };
        std::vector<MenuItem> items = {
            {"Turn off", [this, t] { set_off(t, 1); ticked_.clear(); }, "L2"},
            {"Turn on", [this, t] { set_off(t, 0); ticked_.clear(); }, "R2"},
            {"Remove", [this, t] { remove(t); }},
            {"Add to playlist...", [items_for] { items_for(true); }},
            {"Add to queue...", [items_for] { items_for(false); }},
        };
        if (shows_hidden()) {
            bool any_hidden = false;
            for (int i : t) any_hidden = any_hidden || described(items_[i].id).hidden;
            items.push_back({any_hidden ? "Unhide" : "Hide", [this, t, any_hidden] {
                std::set<std::string> paths;
                for (int i : t)
                    if (i < static_cast<int>(items_.size())) paths.insert(described(items_[i].id).path);
                for (auto& path : paths)
                    if (!path.empty()) app.set_hidden(path, !any_hidden);
                cache_.clear();
                ticked_.clear();
            }});
        }
        items.push_back({"Clear ticks", [this] { ticked_.clear(); }});
        app.menu(title, items);
    }

    void draw(Gfx& g, double t) override {
        std::string right = App::tunes_text(static_cast<size_t>(shown_before(static_cast<int>(items_.size()))), 0);
        int sorted = block_sort();
        if (sorted >= 0) right = std::string("Sort: ") + block_sort_label(sorted) + "   " + right;
        app.draw_header(g, ticking() ? std::to_string(ticked_.size()) + " ticked" : title(), right);
        if (rows_.empty()) {
            draw_empty(g, kHeaderH + 40, empty_text());
            return;
        }
        int n = static_cast<int>(rows_.size()), r = rows(), pos = position();
        list_.clamp(n, r);
        int box = ticking() ? 26 : 0;  // room for the tick boxes
        for (int i = list_.top, line = 0; i < n && line < r; ++i, ++line) {
            int y = kHeaderH + line * kRowH;
            const Row& row = rows_[i];
            bool sel = i == list_.sel;
            draw_row_back(g, y, line, sel);
            if (box) draw_box(g, 8 + kFoldW + (row.inside ? 24 : 0), y, sel, indices(row));
            if (!row.folder) {
                const QueueItem& q = items_[row.first];
                draw_tune(g, q.id, y, sel, row.first == pos, (row.inside ? 24 : 0) + box, t, row.first < pos, q.off);
                continue;
            }
            bool playing = pos >= row.first && pos < row.end, played = row.end <= pos;
            bool all_off = true;
            for (int k : indices(row)) all_off = all_off && items_[k].off;
            played = played || all_off;
            bool open = open_.count(run_key(row.first)) > 0;
            g.text(8, y + 10, open ? "[-]" : "[+]", 14, playing ? theme::ACCENT : played ? theme::HIDDEN_NAME : theme::TEXT_DIM);
            const std::string& source = items_[row.first].folder;
            bool list = source.compare(0, strlen(kPlaylistSource), kPlaylistSource) == 0;
            bool song = !list && is_playable(source);  // the subsongs of one file
            int x = 8 + kFoldW + box;
            if (song) app.draw_chip(g, x, y + 7, kChipW, 22, label_for(source));
            else if (list) draw_list_icon(g, x + 8, y + 6, theme::ACCENT_DIM);
            else draw_folder_icon(g, x + 8, y + 6, theme::ACCENT_DIM);
            std::string pill = (playing ? std::to_string(shown_before(pos + 1) - shown_before(row.first)) + "/" : "") + std::to_string(row.count);
            if (played) g.blend(x, y + 6, kChipW, 24, row_back(y, sel), kPlayedShade);
            int w = g.text_width(pill, 14) + 14, rx = g.w() - 12;
            g.fill(rx - w, y + 8, w, 20, theme::PANEL_HI);
            g.text(rx - w / 2, y + 10, pill, 14, played ? theme::HIDDEN_NAME : theme::TEXT, Align::Center);
            rx -= w + 8;
            g.text_fit(x + kChipW + 10, y + 8, rx - x - kChipW - 10, source_name(source), 18,
                       playing ? theme::ACCENT : played ? theme::HIDDEN_NAME : theme::TEXT, sel ? t - t0(t) : -1);
        }
        list_.draw_scrollbar(g, kHeaderH, r * kRowH, n, r);
    }

    std::string hints() override {
        std::string fold, sort = block_sort() >= 0 ? "R2 Sort   " : "";
        if (list_.sel < static_cast<int>(rows_.size())) {
            const Row& row = rows_[list_.sel];
            bool open = open_.count(run_key(row.first)) > 0;
            if (row.folder && !open) fold = "\xe2\x86\x92 Expand   ";
            else if (row.folder || row.inside) fold = "\xe2\x86\x90 Collapse   ";
        }
        if (!editable()) return play_hint() + "   " + fold + sort + "B Back";
        if (ticking())
            return "X/A Tick   HoldY+\xe2\x86\x91\xe2\x86\x93 More   L2 Off   R2 On   Y Actions   LRL Add   " + sort + "B Done";
        if (is_queue()) return play_hint() + "   " + fold + "X Tick   HoldX Info   Y Menu   HoldY Remove   LRL Add   " + sort + "B Back";
        return play_hint() + "   " + fold + "X Tick   HoldX Info   Y Remove   HoldY " + clear_label() + "   LRL Add   " + sort + "B Back";
    }

protected:

    virtual std::vector<QueueItem> load() = 0;
    virtual void save() = 0;  // items_
    virtual bool editable() const { return true; }
    virtual void play_from(int index) = 0;
    virtual void clear_all() = 0;
    virtual std::string title() = 0;
    virtual std::string empty_text() = 0;
    virtual std::string play_hint() { return "A Play from here"; }
    virtual std::string clear_label() = 0;
    virtual int position() { return -1; }  // the queue: the tune playing
    virtual void set_position(int) {}
    virtual bool shows_hidden() const { return false; }  // a playlist shows hidden tunes with their sign

    bool ticking() const { return !ticked_.empty(); }

    static std::string source_name(const std::string& source) {
        size_t n = strlen(kPlaylistSource);
        if (source.compare(0, n, kPlaylistSource) == 0) return source.substr(n);
        return is_playable(source) ? stem_of(basename_of(source)) : basename_of(source);
    }

    bool shown(int i) const { return !hidden_.count(items_[i].id); }
    // How many entries before this one aren't hidden.
    int shown_before(int i) const { return shown_before_[std::max(0, std::min(i, static_cast<int>(items_.size())))]; }

    // The tunes a row stands for.
    std::vector<int> indices(const Row& row) const {
        std::vector<int> out;
        for (int i = row.first; i < row.end; ++i)
            if (shown(i)) out.push_back(i);
        return out;
    }
    std::vector<int> indices(const std::set<int>& s) const { return std::vector<int>(s.begin(), s.end()); }

    void draw_box(Gfx& g, int x, int y, bool sel, const std::vector<int>& which) {
        size_t on = 0;
        for (int i : which) on += ticked_.count(i);
        Color c = on ? theme::ACCENT : theme::STAR_OFF;
        g.fill(x, y + 10, 16, 16, c);
        if (on < which.size()) g.fill(x + 2, y + 12, 12, 12, sel ? theme::SELECTED : row_back(y, false));
        if (on && on < which.size()) g.fill(x + 5, y + 15, 6, 6, theme::ACCENT);  // some of a group
    }

    // Hidden files stay in the list, in case they are unhidden, but get no row.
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
            if (open_.count(run_key(i))) {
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

    // Highlights the row that shows this entry.
    void select(int index) {
        for (size_t i = 0; i < rows_.size(); ++i) {
            const Row& row = rows_[i];
            bool open = row.folder && open_.count(run_key(row.first));
            if (index >= row.first && index < row.end && !open) list_.sel = static_cast<int>(i);
        }
        list_.clamp(static_cast<int>(rows_.size()), rows());
    }

    void open_group(const Row& row) {
        open_.insert(run_key(row.first));
        build();
        int pos = position();
        if (pos >= row.first && pos < row.end) {  // to what is playing, in the middle of the screen
            select(pos);
            list_.top = list_.sel - rows() / 2;
            list_.clamp(static_cast<int>(rows_.size()), rows());
        } else {  // both parts of a split group unfold, so this row may have moved
            for (size_t i = 0; i < rows_.size(); ++i)
                if (rows_[i].folder && rows_[i].first == row.first) list_.sel = static_cast<int>(i);
            list_.clamp(static_cast<int>(rows_.size()), rows());
        }
    }

    void tick(const Row& row) {
        auto which = indices(row);
        bool all = std::all_of(which.begin(), which.end(), [&](int i) { return ticked_.count(i) > 0; });
        for (int i : which) {
            if (all) ticked_.erase(i);
            else ticked_.insert(i);
        }
    }

    // Y held and the D-pad: ticks every row from where it started to here, as
    // shift and an arrow key do in a list of files.
    void range(Btn b) {
        if (!ranging_) {
            ranging_ = true;
            anchor_ = list_.sel;
            before_range_ = ticked_;
        }
        app.cancel_hold();
        int n = static_cast<int>(rows_.size());
        list_.sel = std::max(0, std::min(n - 1, list_.sel + (b == Btn::Up ? -1 : 1)));
        list_.clamp(n, rows());
        ticked_ = before_range_;
        for (int r = std::min(anchor_, list_.sel); r <= std::max(anchor_, list_.sel); ++r)
            for (int i : indices(rows_[static_cast<size_t>(r)])) ticked_.insert(i);
    }

    // off: 1 turns off, 0 turns on, -1 turns each the other way.
    void set_off(const std::set<int>& which, int off) { set_off(indices(which), off); }
    void set_off(const std::vector<int>& which, int off) {
        if (which.empty()) return;
        int now_off = 0;
        for (int i : which) {
            items_[i].off = off < 0 ? !items_[i].off : off != 0;
            now_off += items_[i].off;
        }
        save();
        std::string n = App::tunes_text(which.size(), 0);
        if (off == 1) app.toast("Turned off " + n, 1.5);
        else if (off == 0) app.toast("Turned on " + n, 1.5);
        else app.toast(std::to_string(now_off) + " of " + n + " now off", 1.5);
    }

    void remove(const std::set<int>& which) { remove(indices(which), ""); }
    void remove(const std::vector<int>& which, const std::string& name) {
        if (which.empty()) return;
        std::set<int> gone(which.begin(), which.end());
        int pos = position(), new_pos = pos, first = *gone.begin();
        std::vector<QueueItem> kept;
        int before = 0;  // kept entries before the one playing
        for (int i = 0; i < static_cast<int>(items_.size()); ++i) {
            if (gone.count(i)) continue;
            if (i < pos) ++before;
            kept.push_back(items_[i]);
        }
        // What plays next stays the same, also when the current tune goes.
        if (pos >= 0) new_pos = gone.count(pos) ? before - 1 : before;
        items_.swap(kept);
        save();
        if (pos >= 0) set_position(new_pos);
        ticked_.clear();
        build();
        select(std::min(first, static_cast<int>(items_.size()) - 1));
        if (!name.empty()) app.toast("Removed " + name + " (" + App::tunes_text(gone.size(), 0) + ")");
        else if (gone.size() > 1) app.toast("Removed " + App::tunes_text(gone.size(), 0));
    }

    // The run of the open group the highlight is in, or {-1, -1}.
    std::pair<int, int> block_run() const {
        if (list_.sel >= static_cast<int>(rows_.size())) return {-1, -1};
        const Row& row = rows_[list_.sel];
        if (!row.inside) return {-1, -1};
        int first = row.first, end = row.first + 1, n = static_cast<int>(items_.size());
        long g = items_[row.first].group;
        while (first > 0 && items_[first - 1].group == g) --first;
        while (end < n && items_[end].group == g) ++end;
        return {first, end};
    }

    int block_sort() const {
        auto run = block_run();
        return run.first < 0 ? -1 : items_[run.first].sort;
    }

    // A right stick press inside an open group: Custom, A-Z, Z-A, [A-Z], [Z-A].
    void sort_block() {
        auto run = block_run();
        if (run.first < 0) return;
        int first = run.first, end = run.second;
        int next = (items_[first].sort + 1) % 5;
        if (items_[first].sort == static_cast<int>(BlockSort::Custom))
            for (int i = first; i < end; ++i) items_[i].order = i - first;  // the order to come back to
        std::vector<int> order;  // old indices, in the new order
        for (int i = first; i < end; ++i) order.push_back(i);
        auto title = [&](int i) { return described(items_[i].id).title; };
        auto format = [&](int i) { return described(items_[i].id).format; };
        std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
            switch (static_cast<BlockSort>(next)) {
                case BlockSort::AZ: return natural_less(title(a), title(b));
                case BlockSort::ZA: return natural_less(title(b), title(a));
                case BlockSort::TypeAZ: return format(a) != format(b) ? format(a) < format(b) : natural_less(title(a), title(b));
                case BlockSort::TypeZA: return format(a) != format(b) ? format(a) < format(b) : natural_less(title(b), title(a));
                default: return items_[a].order < items_[b].order;
            }
        });
        std::map<int, int> moved;  // old index -> new
        std::vector<QueueItem> sorted;
        for (size_t k = 0; k < order.size(); ++k) {
            moved[order[k]] = first + static_cast<int>(k);
            sorted.push_back(items_[order[k]]);
            sorted.back().sort = next;
        }
        int sel_item = rows_[list_.sel].first;
        std::copy(sorted.begin(), sorted.end(), items_.begin() + first);
        std::set<int> ticks;
        for (int i : ticked_) ticks.insert(moved.count(i) ? moved[i] : i);
        ticked_.swap(ticks);
        save();
        int pos = position();
        if (moved.count(pos)) set_position(moved[pos]);
        build();
        select(moved.count(sel_item) ? moved[sel_item] : sel_item);
        app.toast(std::string("Sort: ") + block_sort_label(next), 1.2);
    }

    std::vector<QueueItem> items_;
    std::set<long> hidden_;          // subsong ids
    std::vector<int> shown_before_;  // for every index
    std::vector<Row> rows_;
    // Runs of a group folded open, by group and which of its runs (0 the
    // first): the two parts of a split group open and close on their own.
    std::set<std::pair<long, long>> open_;
    std::pair<long, long> run_key(int i) const {
        long g = items_[i].group, run = 0;
        for (int k = 0; k <= i; ++k)
            if (items_[k].group == g && (k == 0 || items_[k - 1].group != g)) ++run;
        return {g, run};
    }
    std::set<int> ticked_;  // indices
    bool ranging_ = false;
    int anchor_ = 0;
    std::set<int> before_range_;
};

class QueueScreen : public BlockListScreen {
public:
    explicit QueueScreen(App& app) : BlockListScreen(app) {}
    bool is_queue() const override { return true; }

    void on_show() override {
        BlockListScreen::on_show();
        if (first_show_) select(app.db().queue_position());
        first_show_ = false;
    }

protected:
    std::vector<QueueItem> load() override { return app.db().queue(); }
    void save() override { app.db().set_queue(items_); }
    int position() override { return app.db().queue_position(); }
    void set_position(int pos) override { app.db().set_queue_position(pos); }
    std::string title() override { return "Queue"; }
    std::string empty_text() override { return "The queue is empty"; }
    std::string clear_label() override { return "Clear queue"; }

    void play_from(int index) override {
        app.player().stop_shuffle();
        if (app.player().play_queue_index(index)) app.show_now_playing();
        else app.toast("Nothing from here on can be played");
    }

    void clear_all() override {
        app.confirm("Clear the queue? The tune playing plays on.", [this] {
            app.player().clear_queue();
            items_.clear();
            ticked_.clear();
            build();
            app.toast("Queue cleared");
        });
    }

private:
    bool first_show_ = true;
};

class PlaylistScreen : public BlockListScreen {
public:
    PlaylistScreen(App& app, PlaylistRow pl) : BlockListScreen(app), pl_(std::move(pl)) {}

protected:
    std::vector<QueueItem> load() override {
        if (!pl_.dynamic()) return app.db().playlist_entries(pl_.id);
        std::vector<QueueItem> out;
        for (long id : app.db().auto_playlist(pl_)) {
            QueueItem q;
            q.id = id;
            out.push_back(q);
        }
        return out;
    }
    void save() override { if (!pl_.dynamic()) app.db().set_playlist_entries(pl_.id, items_); }
    bool editable() const override { return !pl_.dynamic(); }
    bool shows_hidden() const override { return true; }
    std::string title() override { return pl_.name; }
    std::string empty_text() override {
        if (pl_.min_stars) return "No tunes with these stars yet";
        if (pl_.dynamic()) return "Nothing here yet";
        return "This playlist is empty";
    }
    std::string clear_label() override { return "Empty it"; }

    void play_from(int index) override { app.play_playlist(pl_.name, items_, static_cast<size_t>(index)); }

    void clear_all() override {
        app.confirm("Take every tune out of " + pl_.name + "? The files stay.", [this] {
            items_.clear();
            save();
            ticked_.clear();
            build();
        });
    }

private:
    PlaylistRow pl_;
};

class PlaylistsScreen : public Screen {
public:
    explicit PlaylistsScreen(App& app) : Screen(app) {}
    bool is_playlists() const override { return true; }

    int rows() const { return (kScreenH - kHeaderH - kHintsH) / kRowH; }
    void on_show() override { load(); }
    void load() {
        lists_ = app.db().playlists();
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
        // And whatever the play history says now.
        using A = PlaylistRow::Auto;
        for (auto& h : {std::make_pair(A::MostPlayed, "Most played"), std::make_pair(A::Recent, "Recently played"),
                        std::make_pair(A::Never, "Never played"), std::make_pair(A::Once, "Played once")}) {
            PlaylistRow pl;
            pl.history = h.first;
            pl.name = h.second;
            pl.count = static_cast<int>(app.db().auto_playlist(pl).size());
            stars.push_back(pl);
        }
        lists_.insert(lists_.begin(), stars.begin(), stars.end());
    }
    int count() const { return static_cast<int>(lists_.size()); }

    bool wants_sticks() const override { return true; }

    void key(Btn b) override {
        int n = count();
        switch (b) {
            case Btn::LUp: case Btn::RUp: b = Btn::Up; break;
            case Btn::LDown: case Btn::RDown: b = Btn::Down; break;
            case Btn::LLeft: case Btn::LRight:
                if (!app.repeating() && list_.sel < static_cast<int>(lists_.size())) {
                    PlaylistRow pl = lists_[list_.sel];
                    TuneMaker tunes = [this, pl](int& left_out) {
                        left_out = 0;
                        return app.player().playlist_group(pl.name, entries_of(pl));
                    };
                    if (b == Btn::LLeft) add_to_playlist_menu(app, tunes, nullptr, MenuExtra());
                    else add_to_queue_menu(app, tunes, nullptr, MenuExtra());
                }
                return;
            case Btn::LPress: case Btn::RPress: case Btn::RLeft: case Btn::RRight: return;
            default: break;
        }
        if (list_.key(b, n, rows())) return;
        if (b == Btn::B) {
            app.pop();
            return;
        }
        if (b == Btn::X) {
            app.push(make_text_entry(app, "Name the new playlist", app.db().next_playlist_name(), [this](const std::string& name) {
                long id = app.db().create_playlist(name);
                load();
                for (size_t i = 0; i < lists_.size(); ++i)
                    if (lists_[i].id == id && !lists_[i].dynamic()) list_.sel = static_cast<int>(i);
                app.toast("Made " + name);
            }));
        } else if (b == Btn::A && n) {
            app.push(std::unique_ptr<Screen>(new PlaylistScreen(app, lists_[list_.sel])));
        } else if (b == Btn::Y && n) {
            PlaylistRow pl = lists_[list_.sel];
            auto entries = [this, pl] { return entries_of(pl); };
            std::vector<MenuItem> items = {
                {"Play", [this, pl, entries] { app.play_playlist(pl.name, entries()); }},
                {"Add to queue...", [this, pl, entries] {
                     TuneMaker tunes = [this, pl, entries](int& left_out) {
                         left_out = 0;
                         return app.player().playlist_group(pl.name, entries());
                     };
                     add_to_queue_menu(app, tunes, nullptr, MenuExtra()); }},
                {"Add to playlist...", [this, pl, entries] {
                     TuneMaker tunes = [this, pl, entries](int& left_out) {
                         left_out = 0;
                         return app.player().playlist_group(pl.name, entries());
                     };
                     add_to_playlist_menu(app, tunes, nullptr, MenuExtra()); }},
            };
            if (!pl.dynamic()) {
                items.push_back({"Rename...", [this, pl] {
                    app.push(make_text_entry(app, "Rename " + pl.name, pl.name, [this, pl](const std::string& name) {
                        app.db().rename_playlist(pl.id, name);
                        load();
                    }));
                }});
                items.push_back({"Delete playlist", [this, pl] {
                    app.confirm("Delete " + pl.name + "? The files stay.", [this, pl] {
                        app.db().delete_playlist(pl.id);
                        load();
                    });
                }});
            }
            app.menu(pl.name, items);
        }
    }

    void draw(Gfx& g, double) override {
        app.draw_header(g, "Playlists");
        int n = count();
        if (!n) {
            draw_empty(g, kHeaderH + 40, "No playlists yet");
            g.text(g.w() / 2, kHeaderH + 130, "Press " + App::button_sign(g, "X") + " to make one", 15, theme::TEXT_DIM, Align::Center);
            return;
        }
        int r = rows();
        list_.clamp(n, r);
        for (int i = list_.top, row = 0; i < n && row < r; ++i, ++row) {
            int y = kHeaderH + row * kRowH;
            if (i == list_.sel) g.fill(0, y, g.w(), kRowH, theme::SELECTED);
            const PlaylistRow& pl = lists_[i];
            g.text_fit(20, y + 8, g.w() - 140, pl.name, 18, pl.dynamic() ? theme::STAR : theme::TEXT);
            g.text(g.w() - 16, y + 10, App::tunes_text(static_cast<size_t>(pl.count), 0), 15, theme::TEXT_DIM, Align::Right);
        }
        list_.draw_scrollbar(g, kHeaderH, r * kRowH, n, r);
    }

    std::string hints() override {
        return "A Open   X New playlist   Y Menu   LRL Add   B Back"; }

private:
    std::vector<QueueItem> entries_of(const PlaylistRow& pl) {
        if (!pl.dynamic()) return app.db().playlist_entries(pl.id);
        std::vector<QueueItem> out;
        for (long id : app.db().auto_playlist(pl)) {
            QueueItem q;
            q.id = id;
            out.push_back(q);
        }
        return out;
    }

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
            {"Screen off after idling for (visualizer bypasses this setting)", "screen_off_s", {"Never", "30 seconds", "1 minute", "2 minutes", "5 minutes", "10 minutes"}, {0, 30, 60, 120, 300, 600}, 120},
            {"Loopable section repeats", "loop_passes", {"No loop", "1x", "2x", "3x", "4x", "5x"}, {1, 2, 3, 4, 5, 6}, 2},
            {"Tunes that never end play for", "default_seconds", {"2 minutes", "3 minutes", "5 minutes", "10 minutes"}, {120, 180, 300, 600}, 180},
            {std::string("Screenshot or video capture with ") + kSelectSign + " + " + kStartSign, "screenshots", {"Off", "Screenshot", "Video capture"}, {0, 1, 2}, 1},
            {"Skip with L1/R1 and L2/R2 while the screen is off", "dark_skip", {"Off", "On"}, {0, 1}, 0},
            {"Tracker view for the next tune", "keep_view", {"Back to the default", "Keep the custom view"}, {0, 1}, 0},
            {"Remember tracker view and scrubber across tunes", "keep_modes", {"Off", "On"}, {0, 1}, 0},
        };
    }

    // The rows that fit above the audio load lines, which stay at the bottom.
    static const int kRowH = 52, kFooterH = 54, kTop = kHeaderH + 6;
    int rows() const { return (kScreenH - kHintsH - kFooterH - kTop) / kRowH; }

    void key(Btn b) override {
        auto opts = options();
        int n = static_cast<int>(opts.size());
        if (list_.key(b, n, rows())) return;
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
        int n = static_cast<int>(opts.size()), r = rows();
        list_.clamp(n, r);
        for (int i = list_.top, row = 0; i < n && row < r; ++i, ++row) {
            int y = kTop + row * kRowH;
            bool sel = i == list_.sel;
            if (sel) g.fill(0, y, g.w(), kRowH - 4, theme::SELECTED);
            const Option& o = opts[static_cast<size_t>(i)];
            int cur = app.setting_int(o.key, o.fallback);
            std::string name = "?";
            for (size_t k = 0; k < o.values.size(); ++k)
                if (o.values[k] == cur) name = o.names[k];
            g.text_fit(20, y + 3, g.w() - 50, o.label, 15, theme::TEXT_DIM);
            g.text(20, y + 20, "\xe2\x97\x80  " + name + "  \xe2\x96\xb6", 18, sel ? theme::ACCENT : theme::TEXT);
        }
        if (n > r) list_.draw_scrollbar(g, kTop, r * kRowH, n, r);
        // How hard the current tune is on the CPU, for choosing an engine:
        // pinned above the info bar, on black, whatever the list scrolls to.
        int fy = kScreenH - kHintsH - kFooterH;
        g.fill(0, fy, g.w(), kFooterH, Color{0, 0, 0});
        const AudioStats& st = app.player().output().stats;
        g.text(20, fy + 7, "Audio load " + std::to_string(st.load_pct) + "% of the time available, peak " +
               std::to_string(st.peak_load_pct) + "%, late buffers " + std::to_string(st.late), 14, theme::TEXT_DIM);
        g.text(20, fy + 29, "Engine changes apply from the next tune.", 14, theme::TEXT_DIM);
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
            case Btn::Left: case Btn::Right: case Btn::L2: case Btn::R2: notes_tab_ = !notes_tab_; top_ = 0; break;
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
    std::string hints() override { return "\xe2\x86\x90\xe2\x86\x92/L2/R2 Info / Artist notes   \xe2\x86\x91\xe2\x86\x93 Scroll   L1/R1 Page   B/X/HoldX Back"; }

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
                 app.confirm("Move " + count_of(counts_.missing, "missing tune", "missing tunes") + " to the archive?", [this] {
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
        std::string line = count_of(counts_.tracks, "tune", "tunes") + " indexed, " + std::to_string(counts_.missing) +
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
        else app.toast("Wrote " + count_of(count, "line", "lines") + " to " + basename_of(file), 4);
    }

    ListView list_;
    LibraryCounts counts_;
    double counted_at_ = 0;
};

}  // namespace

// Hold X on a folder: what it holds, its subfolders included.
class FolderInfoScreen : public Screen {
public:
    FolderInfoScreen(App& app, std::string folder) : Screen(app), folder_(std::move(folder)) {
        FolderSummary f = app.db().folder_summary(folder_);
        auto count = count_of;
        lines_.push_back({"Files", count(f.files, "file", "files") + (f.tunes != f.files ? ", " + count(f.tunes, "tune", "tunes") + " with subsongs" : "")});
        std::string length = f.timed ? long_time(f.seconds) : "Unknown";
        if (f.timed && f.timed < f.tunes) length += ", for " + std::to_string(f.timed) + " of " + std::to_string(f.tunes) + " tunes";
        lines_.push_back({"Total length", length});
        lines_.push_back({"Subfolders", f.subfolders ? std::to_string(f.direct_subfolders) + " here, " + std::to_string(f.subfolders) + " in all" : "None"});
        if (f.hidden) lines_.push_back({"Hidden", count(f.hidden, "file", "files")});
        bool first = true;
        for (const auto& fm : f.formats) {
            lines_.push_back({first ? "Formats" : "", fm.first + "   " + count(fm.second, "file", "files")});
            first = false;
        }
        if (!f.files) lines_.push_back({"", "No tunes found here yet"});
    }

    static std::string long_time(double s) {
        long t = std::lround(s);
        if (t >= 3600) return std::to_string(t / 3600) + " h " + std::to_string(t / 60 % 60) + " min";
        if (t >= 60) return std::to_string(t / 60) + " min " + std::to_string(t % 60) + " s";
        return std::to_string(t) + " s";
    }

    void key(Btn b) override {
        switch (b) {
            case Btn::Up: --top_; break;
            case Btn::Down: ++top_; break;
            case Btn::L1: top_ -= rows() - 1; break;
            case Btn::R1: top_ += rows() - 1; break;
            case Btn::B: case Btn::X: case Btn::HoldX: app.pop(); return;  // X opened it
            default: break;
        }
    }

    void draw(Gfx& g, double t) override {
        app.draw_header(g, basename_of(folder_) + " \xc6\x92");
        int n = static_cast<int>(lines_.size()), r = rows();
        top_ = std::max(0, std::min(top_, n - r));
        for (int i = top_, row = 0; i < n && row < r; ++i, ++row) {
            int y = kHeaderH + 6 + row * 27;
            if (row % 2) g.fill(0, y, g.w(), 27, theme::ROW_ALT);
            g.text(20, y + 5, lines_[i].first, 15, theme::TEXT_DIM);
            g.text_fit(170, y + 4, g.w() - 190, lines_[i].second, 16, theme::TEXT, t);
        }
        if (n > r) {
            ListView bar;
            bar.top = top_;
            bar.draw_scrollbar(g, kHeaderH + 6, r * 27, n, r);
        }
    }

    bool animated() const override { return true; }
    std::string hints() override { return "\xe2\x86\x91\xe2\x86\x93 Scroll   L1/R1 Page   B/X/HoldX Back"; }

private:
    int rows() const { return (kScreenH - kHeaderH - 6 - kHintsH) / 27; }
    std::string folder_;
    std::vector<std::pair<std::string, std::string>> lines_;
    int top_ = 0;
};

std::unique_ptr<Screen> make_folder_info(App& app, const std::string& folder) {
    return std::unique_ptr<Screen>(new FolderInfoScreen(app, folder));
}

std::unique_ptr<Screen> make_info(App& app, const std::string& path, int subsong, bool notes) {
    return std::unique_ptr<Screen>(new InfoScreen(app, path, subsong, notes));
}
std::unique_ptr<Screen> make_library(App& app) { return std::unique_ptr<Screen>(new LibraryScreen(app)); }
std::unique_ptr<Screen> make_browser(App& app) { return std::unique_ptr<Screen>(new BrowserScreen(app)); }
std::unique_ptr<Screen> make_now_playing(App& app) { return std::unique_ptr<Screen>(new NowPlayingScreen(app)); }
std::unique_ptr<Screen> make_queue(App& app) { return std::unique_ptr<Screen>(new QueueScreen(app)); }
std::unique_ptr<Screen> make_playlists(App& app) { return std::unique_ptr<Screen>(new PlaylistsScreen(app)); }
std::unique_ptr<Screen> make_settings(App& app) { return std::unique_ptr<Screen>(new SettingsScreen(app)); }
std::unique_ptr<Screen> make_text_entry(App& app, const std::string& title, const std::string& text,
                                        std::function<void(const std::string&)> done) {
    return std::unique_ptr<Screen>(new TextEntryScreen(app, title, text, std::move(done)));
}
std::unique_ptr<Screen> make_menu(App& app, const std::string& title, std::vector<MenuItem> items, MenuExtra extra) {
    return std::unique_ptr<Screen>(new MenuScreen(app, title, std::move(items), std::move(extra)));
}

}  // namespace tp
