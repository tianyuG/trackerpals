// Search: results on top, a keyboard below. The left stick picks a result and
// opens the Add to playlist and Add to queue menus, the right stick and the
// D-pad move over the keys.
#include <algorithm>
#include <chrono>
#include <future>

#include "keyboard.h"
#include "screens.h"
#include "vfs.h"

namespace tp {

namespace {
const int kHeaderH = 34, kHintsH = 24, kRowH = 36, kChipW = 40;
const int kQueryH = 38, kOptionsH = 24;
const size_t kMaxHits = 200;

class SearchScreen : public Screen {
public:
    explicit SearchScreen(App& app) : Screen(app) {}

    bool animated() const override { return true; }
    bool is_search() const override { return true; }
    bool wants_sticks() const override { return true; }
    bool wants_hold(Btn b) const override { return b == Btn::X && !hits_.empty(); }

    int rows() const { return (480 - kHeaderH - kQueryH - kOptionsH - kHintsH - keyboard_.height()) / kRowH; }

    // Something may have been hidden or unhidden: search again, but keep the
    // highlight on the same result (after a menu, Info, or cancelling one).
    void on_show() override {
        stale_ = true;
        keep_sel_ = true;
    }

    void key(Btn b) override {
        int n = static_cast<int>(hits_.size());
        bool changed = false;
        switch (b) {
            case Btn::LUp: if (n) pick(sel_ > 0 ? sel_ - 1 : app.repeating() ? 0 : n - 1); return;
            case Btn::LDown: if (n) pick(sel_ < n - 1 ? sel_ + 1 : app.repeating() ? n - 1 : 0); return;
            case Btn::LLeft: case Btn::LRight:
                if (n && !app.repeating()) {
                    SearchHit hit = hits_[static_cast<size_t>(sel_)];
                    auto tunes = [this, hit](int& left_out) {
                        left_out = 0;
                        std::vector<QueueItem> out;
                        for (long id : app.player().ids_for({{hit.path, hit.subsong}})) {
                            QueueItem q;
                            q.id = id;
                            out.push_back(q);
                            if (hit.subsong < 0) break;
                        }
                        return out;
                    };
                    if (b == Btn::LLeft) add_to_playlist_menu(app, tunes, nullptr, MenuExtra());
                    else add_to_queue_menu(app, tunes, nullptr, MenuExtra());
                }
                return;
            case Btn::LPress: play(); return;
            case Btn::L1: pick(sel_ - rows()); return;
            case Btn::R1: pick(sel_ + rows()); return;
            case Btn::HoldX: info(); return;
            case Btn::B:
                if (keyboard_.text().empty()) app.pop();
                else {
                    keyboard_.erase();
                    changed = true;
                }
                break;
            case Btn::X: by_ = static_cast<SearchBy>((static_cast<int>(by_) + 1) % 3); changed = true; break;
            case Btn::Y: subfolders_ = !subfolders_; changed = true; break;
            default: keyboard_.key(b, changed); break;
        }
        if (changed) this->changed();
    }

    void draw(Gfx& g, double t) override {
        collect();
        app.draw_header(g, "Search", app.bg().status());

        // what is typed
        int y = kHeaderH;
        g.fill(0, y, g.w(), kQueryH, theme::PANEL_HI);
        const std::string& text = keyboard_.text();
        if (text.empty()) g.text(24, y + 7, "Type to search", 20, theme::TEXT_DIM);
        keyboard_.draw_text(g, 12, y + 7, 20, theme::TEXT, t);
        if (!text.empty()) {
            std::string count = hits_.size() >= kMaxHits ? std::to_string(kMaxHits) + "+" : std::to_string(hits_.size());
            g.text(g.w() - 12, y + 10, running_.valid() ? "..." : count + " found", 15, theme::TEXT_DIM, Align::Right);
        }
        y += kQueryH;
        std::string folder = app.browser_folder();
        const char* by[] = {"Track name", "Artist", "File name"};
        std::string where = folder.empty() ? "Whole library"
                            : (subfolders_ ? "This folder + subfolders: " : "This folder: ") + basename_of(folder);
        app.draw_hints(g, std::string("X ") + by[static_cast<int>(by_)] + "   Y " + where, y);
        y += kOptionsH;

        int n = static_cast<int>(hits_.size()), r = rows();
        for (int i = top_, line = 0; i < n && line < r; ++i, ++line, y += kRowH) draw_hit(g, hits_[static_cast<size_t>(i)], y, line, i == sel_, t);
        if (n > r) {
            int h = r * kRowH, bar = std::max(16, h * r / n);
            g.fill(g.w() - 5, kHeaderH + kQueryH + kOptionsH + (h - bar) * top_ / (n - r), 3, bar, theme::ACCENT);
        }
        if (!n && !keyboard_.text().empty() && !running_.valid())
            g.text(g.w() / 2, kHeaderH + kQueryH + kOptionsH + 60, "Nothing found", 18, theme::TEXT_DIM, Align::Center);
        keyboard_.draw(g, g.h() - kHintsH - keyboard_.height());
    }

    std::string hints() override {
        return "UDL Result   PressL Play   LRL Add   L1/R1 Page   R Key   PressR Type   L2/R2 Cursor   HoldX Info   B " +
               std::string(keyboard_.text().empty() ? "Back" : "Delete");
    }

private:
    void pick(int i) {
        int n = static_cast<int>(hits_.size());
        sel_ = std::max(0, std::min(i, n - 1));
        top_ = std::max(0, std::min(std::max(std::min(top_, sel_), sel_ - rows() + 1), std::max(0, n - rows())));
        scroll_start_ = -1;
    }

    void info() {
        if (hits_.empty()) return;
        const SearchHit& hit = hits_[static_cast<size_t>(sel_)];
        app.push(make_info(app, hit.path, hit.subsong, false));
    }

    void play() {
        if (hits_.empty()) return;
        const SearchHit hit = hits_[static_cast<size_t>(sel_)];
        app.play_file(hit.path, hit.subsong);
    }




    void changed() {
        stale_ = true;
        keep_sel_ = false;  // new results start at the top
        collect();
    }

    // Searching a big library takes a moment on the SD card, so it runs beside
    // the picture. The last results stay until the new ones are there.
    void collect() {
        if (running_.valid()) {
            if (running_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
            std::vector<SearchHit> old;
            old.swap(hits_);
            hits_ = running_.get();
            int old_sel = sel_, row = sel_ - top_;
            sel_ = top_ = 0;
            if (keep_sel_ && !hits_.empty()) {
                int at = std::min(old_sel, static_cast<int>(hits_.size()) - 1);  // gone: the row where it was
                if (old_sel >= 0 && old_sel < static_cast<int>(old.size())) {
                    const SearchHit& was = old[static_cast<size_t>(old_sel)];
                    for (size_t i = 0; i < hits_.size(); ++i)
                        if (hits_[i].path == was.path && hits_[i].subsong == was.subsong) {
                            at = static_cast<int>(i);
                            break;
                        }
                }
                top_ = std::max(0, at - row);
                pick(at);
            }
            keep_sel_ = false;
            scroll_start_ = -1;
        }
        if (!stale_) return;
        stale_ = false;
        if (keyboard_.text().empty()) {
            hits_.clear();
            return;
        }
        Database* db = &app.db();
        std::string text = keyboard_.text(), folder = app.browser_folder();
        SearchBy by = by_;
        bool sub = subfolders_ || folder.empty();
        running_ = std::async(std::launch::async, [=] { return db->search(text, by, folder, sub, kMaxHits); });
    }

    void draw_hit(Gfx& g, const SearchHit& hit, int y, int line, bool sel, double t) {
        if (sel) g.fill(0, y, g.w(), kRowH, theme::SELECTED);
        else if (line % 2) g.fill(0, y, g.w(), kRowH, theme::ROW_ALT);
        app.draw_chip(g, 10, y + 7, kChipW, 22, hit.format.substr(0, 4));
        int x = kChipW + 20, right = g.w() - 14;
        std::string dir = hit.path.substr(0, hit.path.find_last_of('/'));
        std::string side = by_ != SearchBy::Artist && subfolders_ ? basename_of(dir) : hit.artist;
        if (!side.empty()) right -= g.text(right, y + 10, g.ellipsize(side, 14, 200), 14, theme::TEXT_DIM, Align::Right) + 12;
        if (sel && scroll_start_ < 0) scroll_start_ = t;
        if (hit.hidden) x += app.draw_hidden(g, x, y + 8);
        g.text_fit(x, y + 8, right - x, by_ == SearchBy::File ? basename_of(hit.path) : hit.title, 18,
                   hit.hidden ? theme::HIDDEN_NAME : theme::TEXT,
                   sel ? t - scroll_start_ : -1);
    }


    Keyboard keyboard_{true, 40};
    SearchBy by_ = SearchBy::Title;
    bool subfolders_ = false;
    std::vector<SearchHit> hits_;
    std::future<std::vector<SearchHit>> running_;
    bool stale_ = false, keep_sel_ = false;
    int sel_ = 0, top_ = 0;
    double scroll_start_ = -1;
};
}  // namespace

std::unique_ptr<Screen> make_search(App& app) { return std::unique_ptr<Screen>(new SearchScreen(app)); }

}  // namespace tp
