#include "pad.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace tp {

namespace {
const char* kPadName = "TRIMUI Player1";
const int kStickOn = 20000, kStickOff = 12000;  // of 32767
const double kRepeatDelay = 0.3, kRepeatEvery = 0.07;

// Key codes measured on a Brick Pro (TG4040): the label printed on each
// button, not its position.
Btn key_button(int code) {
    switch (code) {
        case 305: return Btn::A;
        case 304: return Btn::B;
        case 308: return Btn::X;
        case 307: return Btn::Y;
        case 310: return Btn::L1;
        case 311: return Btn::R1;
        case 314: return Btn::Select;
        case 315: return Btn::Start;
        case 316: return Btn::Menu;
        case 317: return Btn::LPress;
        case 318: return Btn::RPress;
        case 59: return Btn::Fn1;  // KEY_F1, the left one
        case 60: return Btn::Fn2;
        default: return Btn::None;
    }
}

int stick_dir(int value, int state) {
    int limit = state ? kStickOff : kStickOn;
    return value > limit ? 1 : value < -limit ? -1 : 0;
}
}  // namespace

Pad::Pad() { open_device(); }
Pad::~Pad() { close_device(); }

void Pad::close_device() {
    if (fd_ >= 0) close(fd_);
    fd_ = -1;
    held_ = Btn::None;
    l2_ = r2_ = false;
    hat_x_ = hat_y_ = stick_x_ = stick_y_ = right_x_ = right_y_ = 0;
}

void Pad::open_device() {
    if (const char* path = getenv("TP_PAD")) {  // for tests: a pipe of input events
        fd_ = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        return;
    }
    DIR* dir = opendir("/dev/input");
    if (!dir) return;
    while (dirent* d = readdir(dir)) {
        if (strncmp(d->d_name, "event", 5) != 0) continue;
        std::string path = std::string("/dev/input/") + d->d_name;
        int fd = open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        char name[128] = "";
        if (ioctl(fd, EVIOCGNAME(sizeof name - 1), name) >= 0 && strcmp(name, kPadName) == 0) {
            fd_ = fd;
            fprintf(stderr, "buttons: %s (%s)\n", path.c_str(), name);
            break;
        }
        close(fd);
    }
    closedir(dir);
    if (fd_ < 0) fprintf(stderr, "buttons: no input device called \"%s\"\n", kPadName);
}

void Pad::direction(Btn neg, Btn pos, int sign, int& state, double now, const std::function<void(Btn)>& press,
                    const std::function<void(Btn)>& release) {
    if (sign == state) return;
    Btn old = state < 0 ? neg : pos;
    if (state && held_ == old) held_ = Btn::None;
    if (state) release(old);  // the D-pad or stick let go, or pushed the other way
    state = sign;
    if (!sign) return;
    held_ = sign < 0 ? neg : pos;
    repeat_at_ = now + kRepeatDelay;
    press(held_);
}

void Pad::event(const input_event& e, double now, const std::function<void(Btn)>& press,
                const std::function<void(Btn)>& release) {
    if (e.type == EV_KEY && (e.value == 1 || e.value == 0)) {
        Btn b = key_button(e.code);
        // L1 and R1 repeat while held, to page on through a list.
        if (b == Btn::L1 || b == Btn::R1) {
            if (e.value) {
                held_ = b;
                repeat_at_ = now + kRepeatDelay;
            } else if (held_ == b) {
                held_ = Btn::None;
            }
        }
        if (b != Btn::None) (e.value ? press : release)(b);
    } else if (e.type == EV_ABS) {
        switch (e.code) {
            case ABS_HAT0X: direction(Btn::Left, Btn::Right, (e.value > 0) - (e.value < 0), hat_x_, now, press, release); break;
            case ABS_HAT0Y: direction(Btn::Up, Btn::Down, (e.value > 0) - (e.value < 0), hat_y_, now, press, release); break;
            case ABS_X: direction(Btn::LLeft, Btn::LRight, stick_dir(e.value, stick_x_), stick_x_, now, press, release); break;
            case ABS_Y: direction(Btn::LUp, Btn::LDown, stick_dir(e.value, stick_y_), stick_y_, now, press, release); break;
            case ABS_RX: direction(Btn::RLeft, Btn::RRight, stick_dir(e.value, right_x_), right_x_, now, press, release); break;
            case ABS_RY: direction(Btn::RUp, Btn::RDown, stick_dir(e.value, right_y_), right_y_, now, press, release); break;
            // The triggers report 255 when pressed and 0 when released.
            case ABS_Z:
                if (e.value > 127 && !l2_) press(Btn::L2);
                if (e.value <= 127 && l2_) release(Btn::L2);
                l2_ = e.value > 127;
                break;
            case ABS_RZ:
                if (e.value > 127 && !r2_) press(Btn::R2);
                if (e.value <= 127 && r2_) release(Btn::R2);
                r2_ = e.value > 127;
                break;
            default: break;
        }
    }
}

void Pad::poll(double now, const std::function<void(Btn)>& press, const std::function<void(Btn)>& release) {
    if (fd_ < 0) {
        if (now < retry_at_) return;
        retry_at_ = now + 2;
        open_device();
        if (fd_ < 0) return;
    }
    input_event e;
    ssize_t n;
    while ((n = read(fd_, &e, sizeof e)) == static_cast<ssize_t>(sizeof e)) event(e, now, press, release);
    if (n < 0 && errno != EAGAIN && errno != EINTR) {  // the input daemon restarted
        close_device();
        release(Btn::Select);  // or they would seem held from now on
        release(Btn::Start);
        return;
    }
    if (held_ != Btn::None && now >= repeat_at_) {
        repeat_at_ = now + kRepeatEvery;
        repeating_ = true;
        press(held_);
        repeating_ = false;
    }
}

}  // namespace tp
