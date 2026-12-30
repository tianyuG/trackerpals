#include "keyboard.h"

#include <cmath>
#include <vector>

namespace tp {

namespace {

enum class KeyKind { Char, Erase, Shift, Space };  // in search, Shift is the "?" key

struct Key {
    KeyKind kind;
    char lower, upper;
    int col, width;
};

// Shifted, the digits type the marks of a typewriter's top row.
const char kShiftedDigits[] = ".,-_'\"&+()";

const std::vector<std::vector<Key>>& layout() {
    static const std::vector<std::vector<Key>> rows = [] {
        std::vector<std::vector<Key>> out(4);
        const char* digits = "1234567890";
        for (int i = 0; i < 10; ++i) out[0].push_back({KeyKind::Char, digits[i], kShiftedDigits[i], i, 1});
        auto letters = [&](std::vector<Key>& row, const char* s, int col) {
            for (const char* c = s; *c; ++c, ++col) row.push_back({KeyKind::Char, *c, static_cast<char>(*c - 'a' + 'A'), col, 1});
        };
        letters(out[1], "qwertyuiop", 0);
        letters(out[2], "asdfghjkl", 0);
        out[2].push_back({KeyKind::Erase, 0, 0, 9, 1});
        out[3].push_back({KeyKind::Shift, 0, 0, 0, 1});
        letters(out[3], "zxcvbnm", 1);
        out[3].push_back({KeyKind::Space, ' ', ' ', 8, 2});
        return out;
    }();
    return rows;
}

const char* const kErase = "\u2190";
const char* const kSpace = "\u2423";
const char* const kShift = "\u21E7";
const char* const kCapsLock = "\u21EA";
const char* const kMaybe = "\u2370";  // one character or none, in search

// The text as shown: in search a "?" is drawn as its key.
std::string shown(const std::string& text, bool search) {
    if (!search) return text;
    std::string out;
    for (char c : text) out += c == '?' ? std::string(kMaybe) : std::string(1, c);
    return out;
}

}  // namespace

bool Keyboard::key(Btn b, bool& changed) {
    size_t before = text_.size();
    std::string old = text_;
    switch (b) {
        case Btn::Up: case Btn::RUp: move_row(-1); break;
        case Btn::Down: case Btn::RDown: move_row(+1); break;
        case Btn::Left: case Btn::RLeft: move_column(-1); break;
        case Btn::Right: case Btn::RRight: move_column(+1); break;
        case Btn::A: case Btn::RPress: press_key(); break;
        case Btn::L1: case Btn::R1: case Btn::L2: case Btn::R2: {
            Btn left = search_ ? Btn::L2 : Btn::L1, right = search_ ? Btn::R2 : Btn::R1;
            if (b == left) {
                if (cursor_ > 0) --cursor_;
            } else if (b == right) {
                if (cursor_ < text_.size()) ++cursor_;
            } else if (search_) {
                return false;  // L1/R1: the results' pages
            } else if (b == Btn::R2) {
                type(' ');
            } else {
                case_ = case_ == Case::Lower ? Case::Upper : Case::Lower;
            }
            break;
        }
        case Btn::HoldL2:
            if (search_) return false;
            case_ = case_ == Case::Lower ? Case::Caps : Case::Lower;
            break;
        default: return false;
    }
    (void)before;
    changed = text_ != old;
    return true;
}

void Keyboard::press_key() {
    const Key& k = layout()[row_][key_];
    switch (k.kind) {
        case KeyKind::Erase: erase(); break;
        case KeyKind::Shift:
            if (search_) type('?');
            else case_ = case_ == Case::Lower ? Case::Upper : Case::Lower;
            break;
        case KeyKind::Space: type(' '); break;
        case KeyKind::Char: type(upper() ? k.upper : k.lower); break;
    }
}

void Keyboard::type(char c) {
    if (text_.size() >= max_) return;
    if (c == ' ' && (cursor_ == 0 || text_[cursor_ - 1] == ' ')) return;  // no leading or double spaces
    text_.insert(cursor_++, 1, c);
    if (case_ == Case::Upper && c != ' ') case_ = Case::Lower;  // shift is for one character
}

void Keyboard::erase() {
    if (cursor_ == 0) return;
    text_.erase(--cursor_, 1);
}

void Keyboard::move_row(int step) {
    const auto& rows = layout();
    const Key& k = rows[row_][key_];
    int col = k.col + (k.width - 1) / 2;
    if (k.width == 1) column_ = col;  // remembered across the wide key
    else if (column_ < k.col) column_ = col;
    row_ = (row_ + rows.size() + static_cast<size_t>(step + static_cast<int>(rows.size()))) % rows.size();
    key_ = 0;
    while (key_ + 1 < rows[row_].size() && rows[row_][key_ + 1].col <= column_) ++key_;
}

void Keyboard::move_column(int step) {
    size_t n = layout()[row_].size();
    key_ = (key_ + n + static_cast<size_t>(step + static_cast<int>(n))) % n;
    column_ = layout()[row_][key_].col;
}

int Keyboard::draw_text(Gfx& g, int x, int y, int size, Color c, double t) {
    int w = g.text(x, y, shown(text_, search_), size, c);
    if (std::fmod(t, 1.0) < 0.6) {
        int cx = x + 1 + g.text_width(shown(text_.substr(0, cursor_), search_), size);
        g.fill(cx, y + 1, 2, size + 2, theme::ACCENT);
    }
    return w;
}

void Keyboard::draw(Gfx& g, int y) {
    const auto& rows = layout();
    int x0 = (g.w() - kColumns * kKeyW - (kColumns - 1) * kKeyGap) / 2;
    g.fill(0, y, g.w(), height(), theme::PANEL);
    y += 4;
    bool space_sign = g.has_character(kSpace);
    for (size_t r = 0; r < rows.size(); ++r, y += kKeyH + kKeyGap) {
        for (size_t i = 0; i < rows[r].size(); ++i) {
            const Key& k = rows[r][i];
            bool on = r == row_ && i == key_;
            int x = x0 + k.col * (kKeyW + kKeyGap), w = k.width * (kKeyW + kKeyGap) - kKeyGap;
            g.fill(x, y, w, kKeyH, on ? theme::ACCENT : theme::PANEL_HI);
            Color c = on ? theme::BG : theme::TEXT;
            std::string label;
            switch (k.kind) {
                case KeyKind::Char: label = std::string(1, upper() ? k.upper : k.lower); break;
                case KeyKind::Erase: label = kErase; break;
                case KeyKind::Shift:
                    if (search_) {
                        label = kMaybe;
                        break;
                    }
                    label = case_ == Case::Caps ? kCapsLock : kShift;
                    if (case_ == Case::Lower && !on) c = theme::TEXT_DIM;
                    else if (!on) c = theme::ACCENT;
                    break;
                case KeyKind::Space:
                    label = kSpace;
                    if (!space_sign) {  // drawn: the fonts may not have it
                        int sx = x + w / 2 - 10, sy = y + kKeyH - 10;
                        g.fill(sx, sy, 20, 2, c);
                        g.fill(sx, sy - 6, 2, 6, c);
                        g.fill(sx + 18, sy - 6, 2, 6, c);
                        label.clear();
                    }
                    break;
            }
            if (!label.empty()) g.text(x + w / 2, y + 3, label, 18, c, Align::Center, on);
        }
    }
}

}  // namespace tp
