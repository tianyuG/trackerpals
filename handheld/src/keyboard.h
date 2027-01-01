// The on-screen keyboard of search and of the screens that ask for a name.
// The right stick or the D-pad move over the keys and A or a right stick
// press types, and L2/R2 move the text cursor. For a name, L1 is shift (like
// the shift key: one capital) and R1 types a space; holding A on the shift
// key locks capitals. Search ignores case: it has a key for "one character or
// none" (shown as ⍰, typed as ?) in place of shift, and L1/R1 page through
// the results there.
#pragma once

#include <string>

#include "gfx.h"
#include "ui.h"

namespace tp {

class Keyboard {
public:
    Keyboard(bool search, size_t max_length) : search_(search), max_(max_length) {}
    // The highlight is on the name keyboard's shift key, where holding A locks capitals.
    bool on_shift() const;

    // True if it used the button. `changed` is set when the text changed.
    bool key(Btn b, bool& changed);
    void type(char c);
    void erase();  // the character before the cursor
    void set_text(const std::string& t) { text_ = t; cursor_ = t.size(); }
    const std::string& text() const { return text_; }

    int height() const { return 4 * (kKeyH + kKeyGap) + 8; }
    void draw(Gfx& g, int y);  // y: the top of the panel
    // The text with its cursor. Returns the width of the text.
    int draw_text(Gfx& g, int x, int y, int size, Color c, double t);

    enum class Case { Lower, Upper, Caps };
    Case letter_case() const { return case_; }

private:
    static const int kKeyW = 56, kKeyH = 28, kKeyGap = 4, kColumns = 10;
    void move_row(int step);
    void move_column(int step);
    void press_key();
    bool upper() const { return case_ != Case::Lower; }

    std::string text_;
    size_t cursor_ = 0;
    bool search_;
    size_t max_;
    Case case_ = Case::Lower;
    size_t row_ = 1, key_ = 0;
    int column_ = 0;
};

}  // namespace tp
