// The TrimUI Brick Pro's buttons, read straight from the kernel's input
// device. The firmware's input daemon publishes them as "TRIMUI Player1", and
// its SDL2 does not reliably list that pad as a joystick.
#pragma once

#include <linux/input.h>

#include <functional>

#include "ui.h"

namespace tp {

class Pad {
public:
    Pad();
    ~Pad();
    // Calls `press` for every new button press, and again while a direction is held.
    void poll(double now, const std::function<void(Btn)>& press, const std::function<void(Btn)>& release);
    bool repeating() const { return repeating_; }  // during `press`: a held direction, not a new press

private:
    void open_device();
    void close_device();
    void event(const input_event& e, double now, const std::function<void(Btn)>& press, const std::function<void(Btn)>& release);
    void direction(Btn neg, Btn pos, int sign, int& state, double now, const std::function<void(Btn)>& press,
                   const std::function<void(Btn)>& release);

    int fd_ = -1;
    double retry_at_ = 0;
    bool l2_ = false, r2_ = false;
    int hat_x_ = 0, hat_y_ = 0, stick_x_ = 0, stick_y_ = 0, right_x_ = 0, right_y_ = 0;  // -1, 0 or 1
    Btn held_ = Btn::None;
    double repeat_at_ = 0;
    bool repeating_ = false;
};

}  // namespace tp
