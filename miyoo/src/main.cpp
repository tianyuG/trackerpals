// TrackerPals for the Miyoo Mini Plus (Onion) and the TrimUI Brick Pro.
//
//   trackerpals [music folder ...]
//
// Environment, mostly for the desktop build:
//   TP_DATA        where the database goes (default: ./data)
//   TP_FONTS       folder with the DejaVu fonts (default: ./fonts)
//   TP_SCREENSHOT  save the screen to this BMP after TP_KEYS, then quit
//   TP_KEYS        buttons to press at start, e.g. "DOWN,A,START"
//   TP_FRAMES      frames to wait after TP_KEYS before the screenshot

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "engines.h"
#include "ui.h"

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
    if (const char* s = getenv("TP_SCREENSHOT")) cfg.screenshot = s;
    if (const char* k = getenv("TP_KEYS")) cfg.script = k;
    if (const char* f = getenv("TP_FRAMES")) cfg.extra_frames = atoi(f);

    tp::EngineOptions opts;
    opts.rom_dir = "roms";
    opts.songlengths = "Songlengths.md5";
    tp::engines_init(opts);

    // trackerpals --info FILE [SUBSONG]: print what the Info screen reads from a file.
    if (argc >= 3 && std::string(argv[1]) == "--info") {
        tp::Details d;
        std::string err;
        if (!tp::read_details(argv[2], argc > 3 ? atoi(argv[3]) : -1, d, err)) {
            fprintf(stderr, "%s\n", err.c_str());
            return 1;
        }
        printf("title=%s\nartist=%s\nformat=%s\nduration=%.2f\nloop_start=%.2f\nloop_end=%.2f\n", d.title.c_str(),
               d.author.c_str(), d.format.c_str(), d.duration, d.loop_start, d.loop_end);
        for (auto& s : d.notes) {
            printf("[%s]\n", s.heading.c_str());
            for (auto& l : s.lines) printf("%s\n", l.c_str());
        }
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
