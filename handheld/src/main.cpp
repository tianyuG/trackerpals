// TrackerPals for the TrimUI Brick Pro.
//
//   trackerpals [music folder ...]
//
// Environment, mostly for the desktop build:
//   TP_DATA        where the database goes (default: ./data)
//   TP_FONTS       folder with the Iosevka fonts (default: ./fonts)
//   TP_UADE        UADE's folder (default: uade next to the program)
//   TP_SHADERS     folder with the visualizer effects (default: ./shaders)
//   TP_LOOPS       how often --info and --peak count a loop (default: 2)
//   TP_SCREENSHOT  save the screen to this BMP after TP_KEYS, then quit
//   TP_KEYS        buttons to press at start, e.g. "DOWN,A,START"
//   TP_FRAMES      frames to wait after TP_KEYS before the screenshot

#include <dirent.h>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include <unistd.h>

#include "engines.h"
#include "ui.h"

// HVSC's song length list: next to the program, in the data folder, or where
// a copy of HVSC on the card keeps it (Music/C64Music/DOCUMENTS and the like).
static std::string find_songlengths(const tp::AppConfig& cfg) {
    auto exists = [](const std::string& p) { return access(p.c_str(), R_OK) == 0; };
    std::vector<std::string> places = {"Songlengths.md5", cfg.data_dir + "/Songlengths.md5"};
    for (const auto& root : cfg.roots) {
        places.push_back(root + "/Songlengths.md5");
        places.push_back(root + "/DOCUMENTS/Songlengths.md5");
        // One and two folders down: Music/C64Music/DOCUMENTS, Music/HVSC/C64Music/DOCUMENTS.
        std::vector<std::string> level = {root};
        for (int depth = 0; depth < 2; ++depth) {
            std::vector<std::string> next;
            for (const auto& dir : level) {
                DIR* d = opendir(dir.c_str());
                if (!d) continue;
                while (dirent* e = readdir(d)) {
                    if (e->d_name[0] == '.' || (e->d_type != DT_DIR && e->d_type != DT_UNKNOWN)) continue;
                    std::string sub = dir + "/" + e->d_name;
                    if (exists(sub + "/DOCUMENTS/Songlengths.md5")) places.push_back(sub + "/DOCUMENTS/Songlengths.md5");
                    if (depth == 0) next.push_back(sub);
                }
                closedir(d);
            }
            level = std::move(next);
        }
    }
    for (const auto& p : places)
        if (exists(p)) {
            fprintf(stderr, "sid: song lengths from %s\n", p.c_str());
            return p;
        }
    return "";
}

int main(int argc, char** argv) {
#ifdef TP_TRIMUI
    if (argc == 3 && std::string(argv[1]) == "--backlight") {
        tp::restore_backlight(atoi(argv[2]));
        return 0;
    }
#endif
    tp::AppConfig cfg;
    for (int i = 1; i < argc; ++i) cfg.roots.push_back(argv[i]);
    if (cfg.roots.empty()) cfg.roots = {"/mnt/SDCARD/Media/Music", "/mnt/SDCARD/Music"};
    for (auto& r : cfg.roots)
        while (r.size() > 1 && r.back() == '/') r.pop_back();
    const char* data = getenv("TP_DATA");
    const char* fonts = getenv("TP_FONTS");
    cfg.data_dir = data ? data : "data";
    cfg.font_dir = fonts ? fonts : "fonts";
    const char* shaders = getenv("TP_SHADERS");
    cfg.shader_dir = shaders ? shaders : "shaders";
    if (const char* s = getenv("TP_SCREENSHOT")) cfg.screenshot = s;
    if (const char* k = getenv("TP_KEYS")) cfg.script = k;
    if (const char* f = getenv("TP_FRAMES")) cfg.extra_frames = atoi(f);

    tp::EngineOptions opts;
    opts.rom_dir = "roms";
    opts.songlengths = find_songlengths(cfg);
    // UADE's players and helper sit in a folder next to the program.
    if (const char* u = getenv("TP_UADE")) {
        opts.uade_dir = u;
    } else {
        char exe[4096];
        ssize_t n = readlink("/proc/self/exe", exe, sizeof exe - 1);
        std::string dir = n > 0 ? std::string(exe, static_cast<size_t>(n)) : "";
        dir = dir.substr(0, dir.find_last_of('/') + 1) + "uade";
        if (access((dir + "/uadecore").c_str(), X_OK) == 0) opts.uade_dir = dir;
    }
    if (const char* n = getenv("TP_LOOPS")) opts.loop_passes = std::max(1, std::min(3, atoi(n)));  // for --info and --peak
    tp::engines_init(opts);

    // trackerpals --info FILE [SUBSONG]: print what the Info screen reads from a file.
    if (argc >= 3 && std::string(argv[1]) == "--info") {
        tp::Details d;
        std::string err;
        if (!tp::read_details(argv[2], argc > 3 ? atoi(argv[3]) : -1, d, err, tp::find_m3u(argv[2]))) {
            fprintf(stderr, "%s\n", err.c_str());
            return 1;
        }
        printf("subsongs=%d\ncopyright=%s\n", d.subsong_count, d.copyright.c_str());
        printf("title=%s\nartist=%s\nformat=%s\nduration=%.2f\nloop_start=%.2f\nloop_end=%.2f\n", d.title.c_str(),
               d.author.c_str(), d.format.c_str(), d.duration, d.loop_start, d.loop_end);
        for (auto& s : d.notes) {
            printf("[%s]\n", s.heading.c_str());
            for (auto& l : s.lines) printf("%s\n", l.c_str());
        }
        return 0;
    }

    // trackerpals --peak FILE SUBSONG [SECONDS]: play without sound; print the
    // loudest sample (of 32767) and how long it played.
    if (argc >= 4 && std::string(argv[1]) == "--peak") {
        std::string err;
        auto song = tp::open_song(argv[2], atoi(argv[3]), err, tp::find_m3u(argv[2]));
        if (!song) {
            fprintf(stderr, "%s\n", err.c_str());
            return 1;
        }
        std::vector<int16_t> buf(2048);
        long frames = 0, limit = 48000L * (argc > 4 ? atoi(argv[4]) : 5);
        int peak = 0, got;
        while (frames < limit && (got = song->render(buf.data(), 1024)) > 0) {
            for (int i = 0; i < got * 2; ++i) peak = std::max(peak, abs(buf[static_cast<size_t>(i)]));
            frames += got;
            if (got < 1024) break;
        }
        printf("peak=%d\nseconds=%.2f\n", peak, frames / 48000.0);
        return 0;
    }

    tp::App app(cfg);
    std::string err;
    if (!app.init(err)) {
        fprintf(stderr, "trackerpals: %s\n", err.c_str());
        return 1;
    }
    app.run();
    return 0;
}
