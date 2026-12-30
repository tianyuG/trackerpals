// Search: results on top, a keyboard below. The left stick picks a result, the
// right stick and the D-pad move over the keys.
#include <algorithm>
#include <chrono>
#include <future>

#include "screens.h"
#include "vfs.h"

namespace tp {

namespace {
const int kHeaderH = 34, kHintsH = 24, kRowH = 36, kChipW = 40;
const int kQueryH = 38, kOptionsH = 24;
const int kKeyW = 56, kKeyH = 28, kKeyGap = 4, kColumns = 10;
const size_t kMaxHits = 200;

struct Key {
    std::string label;
    char types;  // '\b' deletes
    int col, width;
};

const std::vector<std::vector<Key>>& keyboard() {
    static const std::vector<std::vector<Key>> rows = [] {
        std::vector<std::vector<Key>> out;
        for (const char* line : {"1234567890", "qwertyuiop", "asdfghjkl", "zxcvbnm"}) {
            std::vector<Key> row;
            for (const char* c = line; *c; ++c) row.push_back({std::string(1, *c), *c, static_cast<int>(row.size()), 1});
            out.push_back(row);
        }
        out[2].push_back({"del", '\b', 9, 1});
        out[3].push_back({"space", ' ', 7, 3});
        return out;
    }();
    return rows;
}

class SearchScreen : public Screen {
public:
    explicit SearchScreen(App& app) : Screen(app) {}

    bool animated() const override { return true; }
    bool is_search() const override { return true; }
    bool wants_sticks() const override { return true; }

    int rows() const { return (480 - kHeaderH - kQueryH - kOptionsH - kHintsH - 4 * (kKeyH + kKeyGap) - 8) / kRowH; }

    void on_show() override { stale_ = true; }  // something may have been hidden or unhidden

    void key(Btn b) override {
        int n = static_cast<int>(hits_.size());
        switch (b) {
            case Btn::LUp: if (n) pick((sel_ + n - 1) % n); break;
            case Btn::LDown: if (n) pick((sel_ + 1) % n); break;
            case Btn::L1: case Btn::LLeft: pick(sel_ - rows()); break;
            case Btn::R1: case Btn::LRight: pick(sel_ + rows()); break;
            case Btn::LPress: play(); break;
            case Btn::Up: case Btn::RUp: move_row(-1); break;
            case Btn::Down: case Btn::RDown: move_row(+1); break;
            case Btn::Left: case Btn::RLeft: move_column(-1); break;
            case Btn::Right: case Btn::RRight: move_column(+1); break;
            case Btn::A: case Btn::RPress: type(keyboard()[row_][key_].types); break;
            case Btn::B:
                if (text_.empty()) app.pop();
                else type('\b');
                break;
            case Btn::X: by_ = static_cast<SearchBy>((static_cast<int>(by_) + 1) % 3); changed(); break;
            case Btn::Y: subfolders_ = !subfolders_; changed(); break;
            default: break;
        }
    }

    void draw(Gfx& g, double t) override {
        collect();
        app.draw_header(g, "Search", app.bg().status());

        // what is typed
        int y = kHeaderH;
        g.fill(0, y, g.w(), kQueryH, theme::PANEL_HI);
        if (text_.empty()) g.text(24, y + 7, "Type to search", 20, theme::TEXT_DIM);
        else g.text(12, y + 7, text_, 20, theme::TEXT);
        if (std::fmod(t, 1.0) < 0.6) g.fill(13 + g.text_width(text_, 20), y + 8, 2, 22, theme::ACCENT);
        if (!text_.empty()) {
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
        if (!n && !text_.empty() && !running_.valid())
            g.text(g.w() / 2, kHeaderH + kQueryH + kOptionsH + 60, "Nothing found", 18, theme::TEXT_DIM, Align::Center);
        draw_keyboard(g);
    }

    std::string hints() override {
        return "L Result   PressL Play   R Key   PressR Type   B " + std::string(text_.empty() ? "Back" : "Delete");
    }

private:
    void pick(int i) {
        int n = static_cast<int>(hits_.size());
        sel_ = std::max(0, std::min(i, n - 1));
        top_ = std::max(0, std::min(std::max(std::min(top_, sel_), sel_ - rows() + 1), std::max(0, n - rows())));
        scroll_start_ = -1;
    }

    void play() {
        if (hits_.empty()) return;
        const SearchHit hit = hits_[static_cast<size_t>(sel_)];
        app.play_file(hit.path, hit.subsong);
    }

    void move_row(int step) {
        const auto& rows = keyboard();
        int col = rows[row_][key_].col + (rows[row_][key_].width - 1) / 2;
        if (rows[row_][key_].width == 1) column_ = col;  // remembered across the wide key
        else if (column_ < rows[row_][key_].col) column_ = col;
        row_ = (row_ + rows.size() + static_cast<size_t>(step + static_cast<int>(rows.size()))) % rows.size();
        for (key_ = 0; key_ + 1 < rows[row_].size() && rows[row_][key_ + 1].col <= column_;) ++key_;
    }

    void move_column(int step) {
        size_t n = keyboard()[row_].size();
        key_ = (key_ + n + static_cast<size_t>(step + static_cast<int>(n))) % n;
        column_ = keyboard()[row_][key_].col;
    }

    void type(char c) {
        if (c == '\b') {
            if (text_.empty()) return;
            text_.pop_back();
        } else {
            if (text_.size() >= 40 || (c == ' ' && (text_.empty() || text_.back() == ' '))) return;
            text_ += c;
        }
        changed();
    }

    void changed() {
        stale_ = true;
        collect();
    }

    // Searching a big library takes a moment on the SD card, so it runs beside
    // the picture. The last results stay until the new ones are there.
    void collect() {
        if (running_.valid()) {
            if (running_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
            hits_ = running_.get();
            sel_ = top_ = 0;
            scroll_start_ = -1;
        }
        if (!stale_) return;
        stale_ = false;
        if (text_.empty()) {
            hits_.clear();
            return;
        }
        Database* db = &app.db();
        std::string text = text_, folder = app.browser_folder();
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

    void draw_keyboard(Gfx& g) {
        const auto& rows = keyboard();
        int x0 = (g.w() - kColumns * kKeyW - (kColumns - 1) * kKeyGap) / 2;
        int y = g.h() - kHintsH - 4 - static_cast<int>(rows.size()) * (kKeyH + kKeyGap);
        g.fill(0, y - 4, g.w(), g.h() - kHintsH - y + 4, theme::PANEL);
        for (size_t r = 0; r < rows.size(); ++r, y += kKeyH + kKeyGap) {
            for (size_t k = 0; k < rows[r].size(); ++k) {
                const Key& key = rows[r][k];
                bool on = r == row_ && k == key_;
                int x = x0 + key.col * (kKeyW + kKeyGap), w = key.width * (kKeyW + kKeyGap) - kKeyGap;
                g.fill(x, y, w, kKeyH, on ? theme::ACCENT : theme::PANEL_HI);
                g.text(x + w / 2, y + 3, key.label, 18, on ? theme::BG : theme::TEXT, Align::Center, on);
            }
        }
    }

    std::string text_;
    SearchBy by_ = SearchBy::Title;
    bool subfolders_ = false;
    std::vector<SearchHit> hits_;
    std::future<std::vector<SearchHit>> running_;
    bool stale_ = false;
    int sel_ = 0, top_ = 0;
    double scroll_start_ = -1;
    size_t row_ = 1, key_ = 0;
    int column_ = 0;
};
}  // namespace

std::unique_ptr<Screen> make_search(App& app) { return std::unique_ptr<Screen>(new SearchScreen(app)); }

}  // namespace tp
