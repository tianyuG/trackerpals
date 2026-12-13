// TrackerPals Bench: a first on-device test for the Miyoo Mini Plus port.
//
//  * Lists the music it finds and plays any file live, showing how much of the
//    CPU the engine needs (load) and whether audio arrived late.
//  * Runs a benchmark over the heaviest files of each format with each quality
//    setting, and writes the results to results.txt next to the app.
//  * Shows the name of every button pressed, to confirm the key mapping.
//
// Builds for the device (SDL 1.2 from the Miyoo toolchain) and for a desktop
// with SDL 1.2, where the same keys work on a keyboard.

#include <SDL/SDL.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <time.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "audio_out.h"
#include "engines.h"
#include "font8x8_basic.h"

using namespace tp;

namespace {

const int kRate = 48000;
const int kBlock = 1024;          // frames per audio buffer (~21 ms)
const double kBenchSeconds = 10;  // audio rendered per file and setting
const int kFilesPerFormat = 3;    // heaviest (largest) files kept per extension
const char* kVersion = "0.1";

// Onion's button mapping (src/common/system/keymap_sw.h in OnionUI/Onion).
const SDLKey BTN_A = SDLK_SPACE, BTN_B = SDLK_LCTRL, BTN_X = SDLK_LSHIFT, BTN_Y = SDLK_LALT;
const SDLKey BTN_L1 = SDLK_e, BTN_R1 = SDLK_t, BTN_L2 = SDLK_TAB, BTN_R2 = SDLK_BACKSPACE;
const SDLKey BTN_SELECT = SDLK_RCTRL, BTN_START = SDLK_RETURN, BTN_MENU = SDLK_ESCAPE;

std::string button_name(SDLKey k) {
    switch (k) {
        case SDLK_UP: return "UP";
        case SDLK_DOWN: return "DOWN";
        case SDLK_LEFT: return "LEFT";
        case SDLK_RIGHT: return "RIGHT";
        case SDLK_SPACE: return "A";
        case SDLK_LCTRL: return "B";
        case SDLK_LSHIFT: return "X";
        case SDLK_LALT: return "Y";
        case SDLK_e: return "L1";
        case SDLK_t: return "R1";
        case SDLK_TAB: return "L2";
        case SDLK_BACKSPACE: return "R2";
        case SDLK_RCTRL: return "SELECT";
        case SDLK_RETURN: return "START";
        case SDLK_ESCAPE: return "MENU";
        case SDLK_POWER: return "POWER";
        default: return "?";
    }
}

std::string read_line(const char* path) {
    std::ifstream f(path);
    std::string s;
    std::getline(f, s);
    return s;
}

std::string device_info() {
    std::string cur = read_line("/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq");
    std::string max = read_line("/sys/devices/system/cpu/cpu0/cpufreq/cpuinfo_max_freq");
    std::string gov = read_line("/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor");
    long total = 0, avail = 0;
    std::ifstream mem("/proc/meminfo");
    std::string key;
    long val;
    std::string unit;
    while (mem >> key >> val >> unit) {
        if (key == "MemTotal:") total = val;
        if (key == "MemAvailable:") avail = val;
    }
    char buf[160];
    snprintf(buf, sizeof buf, "CPU %s/%s MHz %s  RAM %ld/%ld MB free",
             cur.empty() ? "?" : std::to_string(std::stol(cur) / 1000).c_str(),
             max.empty() ? "?" : std::to_string(std::stol(max) / 1000).c_str(),
             gov.empty() ? "" : gov.c_str(), avail / 1024, total / 1024);
    return buf;
}

double thread_cpu_s() {
    timespec ts;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}

double wall_s() {
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}

struct FileEntry {
    std::string path;
    std::string name;
    std::string ext;
    long size = 0;
};

void scan(const std::string& dir, int depth, std::vector<FileEntry>& out) {
    if (depth > 8 || out.size() > 20000) return;
    DIR* d = opendir(dir.c_str());
    if (!d) return;
    std::vector<std::string> subdirs;
    while (dirent* e = readdir(d)) {
        if (e->d_name[0] == '.') continue;
        std::string p = dir + "/" + e->d_name;
        struct stat st;
        if (stat(p.c_str(), &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            subdirs.push_back(p);
        } else if (S_ISREG(st.st_mode) && family_of(p) != Family::None) {
            out.push_back({p, e->d_name, extension_of(p), static_cast<long>(st.st_size)});
        }
    }
    closedir(d);
    for (auto& s : subdirs) scan(s, depth + 1, out);
}

std::string fit(const std::string& s, size_t n) {
    if (s.size() <= n) return s;
    return n > 1 ? s.substr(0, n - 1) + "~" : s.substr(0, n);
}

std::string upper(std::string s) {
    for (auto& c : s) c = static_cast<char>(toupper(static_cast<unsigned char>(c)));
    return s;
}

// ---- drawing -----------------------------------------------------------

struct Gfx {
    SDL_Surface* video = nullptr;
    SDL_Surface* screen = nullptr;
    int w = 640, h = 480;

    Uint32 rgb(int r, int g, int b) const { return SDL_MapRGB(screen->format, r, g, b); }

    void fill(int x, int y, int ww, int hh, Uint32 c) {
        SDL_Rect r = {static_cast<Sint16>(x), static_cast<Sint16>(y), static_cast<Uint16>(ww), static_cast<Uint16>(hh)};
        SDL_FillRect(screen, &r, c);
    }

    // 8x8 font drawn `scale` times larger.
    void text(int x, int y, const std::string& s, Uint32 c, int scale = 2) {
        for (unsigned char ch : s) {
            const unsigned char* g = font8x8_basic[ch < 128 ? ch : '?'];
            for (int row = 0; row < 8; ++row)
                for (int col = 0; col < 8; ++col)
                    if (g[row] & (1 << col)) fill(x + col * scale, y + row * scale, scale, scale, c);
            x += 8 * scale;
        }
    }

    void present() {
        SDL_BlitSurface(screen, nullptr, video, nullptr);
        SDL_Flip(video);
    }
};

// ---- the app -----------------------------------------------------------

struct BenchResult {
    std::string ext, name, variant;
    Family family;
    int variant_idx;
    double speed;  // seconds of audio per second of CPU
};

class App {
public:
    explicit App(std::vector<std::string> roots) : roots_(std::move(roots)) {
        outs_[0].reset(make_sdl_audio());
        outs_[1].reset(make_miao_audio());
    }

    ~App() {
        stop_playback();
        bench_cancel_ = true;
        if (bench_thread_.joinable()) bench_thread_.join();
    }

    bool init(std::string& err) {
        if (SDL_Init(SDL_INIT_VIDEO) < 0) {
            err = SDL_GetError();
            return false;
        }
        SDL_ShowCursor(SDL_DISABLE);
        SDL_EnableKeyRepeat(300, 60);
        gfx_.video = SDL_SetVideoMode(640, 480, 32, SDL_HWSURFACE);
        if (!gfx_.video) {
            err = SDL_GetError();
            return false;
        }
        gfx_.screen = SDL_CreateRGBSurface(SDL_HWSURFACE, 640, 480, 32, 0, 0, 0, 0);
        info_ = device_info();
        for (auto& r : roots_) scan(r, 0, files_);
        std::sort(files_.begin(), files_.end(),
                  [](const FileEntry& a, const FileEntry& b) { return a.path < b.path; });
        log("TrackerPals Bench " + std::string(kVersion));
        log(std::to_string(files_.size()) + " playable files found");
        return true;
    }

    void run() {
        const char* shot = getenv("TP_SCREENSHOT");
        int frame = 0;
        while (!quit_) {
            SDL_Event e;
            while (SDL_PollEvent(&e)) {
                if (e.type == SDL_QUIT) quit_ = true;
                if (e.type == SDL_KEYDOWN) on_key(e.key.keysym.sym);
            }
            draw();
            gfx_.present();
            if (shot && ++frame >= 3 && !bench_running_) {
                SDL_SaveBMP(gfx_.screen, shot);
                quit_ = true;
            }
            if (++ticks_ % 30 == 0) info_ = device_info();
            SDL_Delay(33);
        }
    }

    // Test hooks for the desktop screenshot tool.
    void select(int i) { sel_ = std::min(std::max(i, 0), static_cast<int>(files_.size()) - 1); }
    void press(SDLKey k) { on_key(k); }

private:
    void log(const std::string& s) {
        std::lock_guard<std::mutex> lock(log_mu_);
        log_.push_back(s);
        if (log_.size() > 400) log_.erase(log_.begin());
    }

    AudioOut& out() { return *outs_[out_idx_]; }

    void on_key(SDLKey k) {
        last_key_ = button_name(k) + " (sdl " + std::to_string(static_cast<int>(k)) + ")";
        int n = static_cast<int>(files_.size());
        if (k == BTN_MENU) {
            quit_ = true;
        } else if (k == BTN_SELECT) {
            show_log_ = !show_log_;
        } else if (k == BTN_Y) {
            start_bench();
        } else if (k == BTN_B) {
            if (bench_running_) bench_cancel_ = true;
            else if (playing_) stop_playback();
            else show_log_ = false;
        } else if (show_log_) {
            if (k == SDLK_UP) log_scroll_ += 1;
            if (k == SDLK_DOWN) log_scroll_ = std::max(0, log_scroll_ - 1);
        } else if (k == SDLK_UP && n) {
            sel_ = (sel_ + n - 1) % n;
        } else if (k == SDLK_DOWN && n) {
            sel_ = (sel_ + 1) % n;
        } else if (k == BTN_L1 && n) {
            sel_ = std::max(0, sel_ - kListRows);
        } else if (k == BTN_R1 && n) {
            sel_ = std::min(n - 1, sel_ + kListRows);
        } else if (k == BTN_A && n && !bench_running_) {
            variant_ = 0;
            play(files_[sel_].path);
        } else if ((k == SDLK_LEFT || k == SDLK_RIGHT) && playing_) {
            int count = static_cast<int>(variants_of(family_of(playing_path_)).size());
            if (count > 1) {
                variant_ = (variant_ + (k == SDLK_RIGHT ? 1 : count - 1)) % count;
                play(playing_path_);
            }
        } else if (k == BTN_X && !bench_running_) {
            bool was = playing_;
            stop_playback();
            out_idx_ = 1 - out_idx_;
            if (was) play(playing_path_);
        }
    }

    void play(const std::string& path) {
        stop_playback();
        std::string err;
        std::unique_ptr<Song> t = open_song(path, -1, options_for_variant(family_of(path), variant_), err);
        playing_path_ = path;
        if (!t) {
            status_ = "Cannot open: " + err;
            return;
        }
        now_title_ = t->title;
        {
            std::lock_guard<std::mutex> lock(track_mu_);
            track_ = std::move(t);
            ended_ = false;
        }
        bool ok = out().start(kRate, kBlock, [this](int16_t* buf, int frames) { fill(buf, frames); }, err);
        if (!ok) {
            status_ = std::string(out().name()) + " audio failed: " + err;
            log(status_);
            std::lock_guard<std::mutex> lock(track_mu_);
            track_.reset();
            return;
        }
        playing_ = true;
        play_started_ = wall_s();
        status_ = "Playing through " + std::string(out().name());
    }

    void fill(int16_t* buf, int frames) {
        std::lock_guard<std::mutex> lock(track_mu_);
        int got = 0;
        if (track_ && !ended_) got = track_->render(buf, frames);
        if (got < frames) {
            std::memset(buf + 2 * got, 0, static_cast<size_t>(frames - got) * 4);
            if (track_) ended_ = true;
        }
    }

    void stop_playback() {
        if (!playing_) return;
        // Remember the numbers before the next start resets them.
        last_stats_ = "last: load " + std::to_string(out().stats.load_pct.load()) + "% peak " +
                      std::to_string(out().stats.peak_load_pct.load()) + "% late " +
                      std::to_string(out().stats.late.load());
        out().stop();
        playing_ = false;
        std::lock_guard<std::mutex> lock(track_mu_);
        track_.reset();
        status_ = "Stopped";
    }

    // ---- benchmark ----

    void start_bench() {
        if (bench_running_) return;
        if (bench_thread_.joinable()) bench_thread_.join();
        stop_playback();
        bench_cancel_ = false;
        bench_running_ = true;
        show_log_ = true;
        log_scroll_ = 0;
        bench_thread_ = std::thread([this] { bench_main(); bench_running_ = false; });
    }

    std::vector<FileEntry> bench_files() {
        std::map<std::string, std::vector<FileEntry>> by_ext;
        for (auto& f : files_) by_ext[f.ext].push_back(f);
        std::vector<FileEntry> picked;
        for (auto& kv : by_ext) {
            auto& v = kv.second;
            std::sort(v.begin(), v.end(), [](const FileEntry& a, const FileEntry& b) { return a.size > b.size; });
            for (size_t i = 0; i < v.size() && i < static_cast<size_t>(kFilesPerFormat); ++i) picked.push_back(v[i]);
        }
        return picked;
    }

    static const char* verdict(double speed) {
        // Audio gets one core; the UI and the other core's jobs need headroom.
        if (speed >= 2.0) return "OK";
        if (speed >= 1.25) return "TIGHT";
        return "SLOW";
    }

    void bench_main() {
        std::vector<FileEntry> picked = bench_files();
        log("--- benchmark: " + std::to_string(picked.size()) + " files, " +
            std::to_string(static_cast<int>(kBenchSeconds)) + " s of audio each ---");
        std::vector<BenchResult> results;
        std::vector<int16_t> buf(kBlock * 2);
        for (auto& f : picked) {
            Family fam = family_of(f.path);
            const auto& vars = variants_of(fam);
            for (size_t v = 0; v < vars.size() && !bench_cancel_; ++v) {
                std::string err;
                std::unique_ptr<Song> t = open_song(f.path, -1, options_for_variant(fam, static_cast<int>(v)), err);
                if (!t) {
                    log("  " + fit(f.name, 24) + ": " + err);
                    break;
                }
                long target = static_cast<long>(kBenchSeconds * kRate), done = 0;
                double c0 = thread_cpu_s();
                while (done < target && !bench_cancel_) {
                    int got = t->render(buf.data(), kBlock);
                    done += got;
                    if (got < kBlock) break;
                }
                double cpu = thread_cpu_s() - c0;
                if (bench_cancel_) break;
                if (done < kRate) {
                    log("  " + fit(f.name, 24) + ": under 1 s long, skipped");
                    break;
                }
                double speed = (static_cast<double>(done) / kRate) / std::max(cpu, 1e-6);
                results.push_back({f.ext, f.name, vars[v], fam, static_cast<int>(v), speed});
                char line[96];
                snprintf(line, sizeof line, "%-4s %-16s %-12s %5.1fx %s", upper(f.ext).c_str(),
                         fit(f.name, 16).c_str(), vars[v].c_str(), speed, verdict(speed));
                log(line);
            }
            if (bench_cancel_) break;
        }
        if (bench_cancel_) {
            log("--- cancelled ---");
            return;
        }
        // Worst case per format and setting.
        std::map<std::string, std::pair<double, std::string>> worst;
        for (auto& r : results) {
            std::string key = upper(r.ext) + " " + r.variant;
            auto it = worst.find(key);
            if (it == worst.end() || r.speed < it->second.first) worst[key] = {r.speed, r.name};
        }
        log("--- slowest file per format and setting ---");
        for (auto& kv : worst) {
            char line[96];
            snprintf(line, sizeof line, "%-22s %5.1fx %s", kv.first.c_str(), kv.second.first, verdict(kv.second.first));
            log(line);
        }
        write_results(results, worst);
    }

    void write_results(const std::vector<BenchResult>& results,
                       const std::map<std::string, std::pair<double, std::string>>& worst) {
        std::ofstream f("results.txt");
        time_t now = time(nullptr);
        utsname u{};
        uname(&u);
        f << "TrackerPals Bench " << kVersion << "  " << ctime(&now);
        f << device_info() << "\n" << u.sysname << " " << u.release << " " << u.machine << "\n";
        f << "Speed = seconds of audio rendered per second of CPU on one core, at " << kRate << " Hz.\n";
        f << "OK >= 2.0x, TIGHT >= 1.25x, SLOW below that.\n\n";
        f << "Slowest file per format and setting:\n";
        for (auto& kv : worst) {
            char line[200];
            snprintf(line, sizeof line, "  %-22s %6.2fx %-6s %s\n", kv.first.c_str(), kv.second.first,
                     verdict(kv.second.first), kv.second.second.c_str());
            f << line;
        }
        f << "\nEvery run:\n";
        for (auto& r : results) {
            char line[300];
            snprintf(line, sizeof line, "  %-5s %-14s %6.2fx  %s\n", upper(r.ext).c_str(), r.variant.c_str(),
                     r.speed, r.name.c_str());
            f << line;
        }
        log(f ? "Saved results.txt in the app folder" : "Could not write results.txt");
    }

    // ---- screen ----

    static const int kListRows = 17;

    void draw() {
        Uint32 bg = gfx_.rgb(16, 18, 28), fg = gfx_.rgb(220, 222, 230), dim = gfx_.rgb(120, 126, 150);
        Uint32 acc = gfx_.rgb(255, 196, 64), hi = gfx_.rgb(48, 56, 92), good = gfx_.rgb(110, 220, 130),
               bad = gfx_.rgb(255, 110, 100);
        gfx_.fill(0, 0, gfx_.w, gfx_.h, bg);
        gfx_.text(8, 6, "TRACKERPALS BENCH", acc);
        gfx_.text(8 + 18 * 16, 6, std::string("out:") + out().name(), fg);
        gfx_.text(8, 28, fit(info_, 78), dim, 1);
        gfx_.fill(0, 42, gfx_.w, 2, hi);

        int y0 = 50;
        if (show_log_) {
            std::lock_guard<std::mutex> lock(log_mu_);
            const int rows = 34;  // 8 px font in this view, so a results line fits
            int end = static_cast<int>(log_.size()) - log_scroll_;
            int start = std::max(0, end - rows);
            for (int i = start, row = 0; i < end; ++i, ++row) {
                const std::string& s = log_[i];
                Uint32 c = s.find("SLOW") != std::string::npos ? bad
                         : s.find("TIGHT") != std::string::npos ? acc
                         : s.find(" OK") != std::string::npos ? good : fg;
                gfx_.text(8, y0 + row * 11, fit(s, 78), c, 1);
            }
            if (bench_running_) gfx_.text(8, 440, "Benchmark running...  B cancel", acc);
            else gfx_.text(8, 440, "UP/DOWN scroll  SELECT back  Y again", dim);
        } else {
            int n = static_cast<int>(files_.size());
            if (n == 0) {
                gfx_.text(8, y0, "No music found. Put files in", fg);
                gfx_.text(8, y0 + 20, "/mnt/SDCARD/Media/Music", acc);
            }
            int top = std::min(std::max(0, sel_ - kListRows / 2), std::max(0, n - kListRows));
            for (int i = top, row = 0; i < n && row < kListRows; ++i, ++row) {
                int y = y0 + row * 18;
                if (i == sel_) gfx_.fill(0, y - 1, gfx_.w, 18, hi);
                std::string ext = upper(files_[i].ext).substr(0, 4);
                gfx_.text(8, y, ext, acc);
                gfx_.text(8 + 5 * 16, y, fit(files_[i].name, 34), i == sel_ ? fg : dim);
            }
            if (n > kListRows) {
                int bar_h = std::max(10, 306 * kListRows / n);
                int bar_y = y0 + (306 - bar_h) * sel_ / std::max(1, n - 1);
                gfx_.fill(gfx_.w - 5, bar_y, 3, bar_h, dim);
            }
        }

        // Now playing / status panel.
        int py = 360;
        gfx_.fill(0, py - 6, gfx_.w, 2, hi);
        if (!show_log_) {
            if (playing_) {
                AudioStats& s = out().stats;
                int secs = static_cast<int>(wall_s() - play_started_);
                const auto& vars = variants_of(family_of(playing_path_));
                std::string var = vars.empty() ? "" : vars[variant_];
                gfx_.text(8, py, fit(now_title_, 38), fg);
                char line[96];
                snprintf(line, sizeof line, "%s  load %d%% peak %d%%  late %d  %d:%02d", var.c_str(),
                         s.load_pct.load(), s.peak_load_pct.load(), s.late.load(), secs / 60, secs % 60);
                int load = s.load_pct.load();
                gfx_.text(8, py + 20, fit(line, 78), load >= 80 ? bad : load >= 50 ? acc : good, 1);
                if (ended_) gfx_.text(8, py + 32, "(song ended)", dim, 1);
            } else {
                gfx_.text(8, py, fit(status_.empty() ? "Ready" : status_, 38), fg);
                if (!last_stats_.empty()) gfx_.text(8, py + 20, last_stats_, dim, 1);
            }
            if (playing_ && !status_.empty()) gfx_.text(8, py + 44, fit(status_, 78), dim, 1);
            gfx_.text(8, 420, "A play  B stop  </> quality  X output", dim);
            gfx_.text(8, 440, "Y benchmark  SELECT results  MENU quit", dim);
        }
        gfx_.text(8, 462, "key: " + (last_key_.empty() ? std::string("press any button") : last_key_), dim, 1);
    }

    std::vector<std::string> roots_;
    std::vector<FileEntry> files_;
    Gfx gfx_;
    std::string info_, status_, last_key_, now_title_, playing_path_, last_stats_;
    int sel_ = 0, variant_ = 0, out_idx_ = 0, log_scroll_ = 0;
    bool quit_ = false, show_log_ = false, playing_ = false;
    double play_started_ = 0;
    long ticks_ = 0;

    std::unique_ptr<AudioOut> outs_[2];
    std::mutex track_mu_;
    std::unique_ptr<Song> track_;
    std::atomic<bool> ended_{false};

    std::thread bench_thread_;
    std::atomic<bool> bench_running_{false}, bench_cancel_{false};
    std::mutex log_mu_;
    std::vector<std::string> log_;
};

}  // namespace

int main(int argc, char** argv) {
    std::vector<std::string> roots;
    for (int i = 1; i < argc; ++i) roots.push_back(argv[i]);
    if (roots.empty()) roots = {"/mnt/SDCARD/Media/Music", "/mnt/SDCARD/Music", "samples"};
    EngineOptions opts;
    opts.sample_rate = kRate;
    opts.rom_dir = "roms";
    engines_init(opts);

    App app(roots);
    std::string err;
    if (!app.init(err)) {
        fprintf(stderr, "init failed: %s\n", err.c_str());
        return 1;
    }
    if (const char* sel = getenv("TP_SELECT")) app.select(atoi(sel));
    if (const char* keys = getenv("TP_KEYS")) {  // e.g. "Y" or "SELECT", for screenshots
        std::string k = keys;
        if (k == "Y") app.press(BTN_Y);
        if (k == "SELECT") app.press(BTN_SELECT);
        if (k == "A") app.press(BTN_A);
    }
    app.run();
    SDL_Quit();
    return 0;
}
