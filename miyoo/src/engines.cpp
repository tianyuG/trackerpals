#include "engines.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>
#include <iterator>
#include <set>

#include <gme/gme.h>
#include <libopenmpt/libopenmpt.h>
#include <sidplayfp/SidConfig.h>
#include <sidplayfp/SidInfo.h>
#include <sidplayfp/SidTune.h>
#include <sidplayfp/SidTuneInfo.h>
#include <sidplayfp/builders/resid.h>
#include <sidplayfp/builders/residfp.h>
#include <sidplayfp/sidplayfp.h>

namespace tp {

namespace {

std::string g_rom_dir;

std::vector<uint8_t> read_file(const std::string& path, size_t limit = 64u << 20) {
    std::vector<uint8_t> data;
    std::ifstream f(path, std::ios::binary);
    if (!f) return data;
    data.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    if (data.size() > limit) data.clear();
    return data;
}

std::string basename_of(const std::string& path) {
    size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

const std::set<std::string>& openmpt_extensions() {
    static std::set<std::string> exts = [] {
        std::set<std::string> s;
        const char* list = openmpt_get_supported_extensions();  // "mod;xm;it;..."
        std::string cur;
        for (const char* p = list; ; ++p) {
            if (*p == ';' || *p == '\0') {
                if (!cur.empty()) s.insert(cur);
                cur.clear();
                if (*p == '\0') break;
            } else {
                cur += static_cast<char>(std::tolower(static_cast<unsigned char>(*p)));
            }
        }
        openmpt_free_string(list);
        return s;
    }();
    return exts;
}

// ---- libopenmpt --------------------------------------------------------

class OpenmptTrack : public Track {
public:
    OpenmptTrack(openmpt_module* mod, int rate, std::string name)
        : mod_(mod), rate_(rate), name_(std::move(name)) {}
    ~OpenmptTrack() override { openmpt_module_destroy(mod_); }

    int render(int16_t* out, int frames) override {
        int done = 0;
        while (done < frames) {
            size_t n = openmpt_module_read_interleaved_stereo(
                mod_, rate_, static_cast<size_t>(frames - done), out + 2 * done);
            if (n == 0) break;
            done += static_cast<int>(n);
        }
        return done;
    }

    std::string title() const override {
        const char* t = openmpt_module_get_metadata(mod_, "title");
        std::string s = t ? t : "";
        openmpt_free_string(t);
        return s.empty() ? name_ : s;
    }

    int subsongs() const override { return openmpt_module_get_num_subsongs(mod_); }

private:
    openmpt_module* mod_;
    int rate_;
    std::string name_;
};

std::unique_ptr<Track> open_openmpt(const std::string& path, int rate, int variant, std::string& err) {
    std::vector<uint8_t> data = read_file(path);
    if (data.empty()) {
        err = "cannot read file";
        return nullptr;
    }
    int error = 0;
    const char* message = nullptr;
    openmpt_module* mod = openmpt_module_create_from_memory2(
        data.data(), data.size(), nullptr, nullptr, nullptr, nullptr, &error, &message, nullptr);
    if (!mod) {
        err = message ? message : "libopenmpt could not load it";
        openmpt_free_string(message);
        return nullptr;
    }
    openmpt_free_string(message);
    // 8-tap windowed sinc is libopenmpt's default; 4 is cubic, 2 linear, 1 none.
    static const int taps[] = {8, 4, 2, 1};
    openmpt_module_set_render_param(mod, OPENMPT_MODULE_RENDER_INTERPOLATIONFILTER_LENGTH,
                                    taps[std::min(std::max(variant, 0), 3)]);
    openmpt_module_set_repeat_count(mod, 0);
    return std::unique_ptr<Track>(new OpenmptTrack(mod, rate, basename_of(path)));
}

// ---- Game_Music_Emu ----------------------------------------------------

class GmeTrack : public Track {
public:
    GmeTrack(Music_Emu* emu, std::string name) : emu_(emu), name_(std::move(name)) {}
    ~GmeTrack() override { gme_delete(emu_); }

    int render(int16_t* out, int frames) override {
        if (gme_track_ended(emu_)) return 0;
        if (gme_play(emu_, frames * 2, out)) return 0;
        return frames;
    }

    std::string title() const override {
        gme_info_t* info = nullptr;
        std::string s;
        if (!gme_track_info(emu_, &info, 0) && info) {
            s = info->song && *info->song ? info->song : (info->game ? info->game : "");
            gme_free_info(info);
        }
        return s.empty() ? name_ : s;
    }

    int subsongs() const override { return gme_track_count(emu_); }

private:
    Music_Emu* emu_;
    std::string name_;
};

std::unique_ptr<Track> open_gme(const std::string& path, int rate, int variant, std::string& err) {
    (void)variant;
    Music_Emu* emu = nullptr;
    if (gme_err_t e = gme_open_file(path.c_str(), &emu, rate)) {
        err = e;
        return nullptr;
    }
    gme_ignore_silence(emu, 1);
    if (gme_err_t e = gme_start_track(emu, 0)) {
        err = e;
        gme_delete(emu);
        return nullptr;
    }
    return std::unique_ptr<Track>(new GmeTrack(emu, basename_of(path)));
}

// ---- libsidplayfp ------------------------------------------------------

class SidTrack : public Track {
public:
    sidplayfp engine;
    std::unique_ptr<sidbuilder> builder;
    std::unique_ptr<SidTune> tune;
    std::vector<uint8_t> kernal, basic, chargen;
    std::string name;

    int render(int16_t* out, int frames) override {
        // play() takes a sample count (both channels) and returns how many it made.
        return static_cast<int>(engine.play(out, static_cast<uint_least32_t>(frames * 2)) / 2);
    }

    std::string title() const override {
        const SidTuneInfo* info = tune->getInfo();
        if (info->numberOfInfoStrings() > 0 && *info->infoString(0)) return info->infoString(0);
        return name;
    }

    int subsongs() const override { return static_cast<int>(tune->getInfo()->songs()); }
};

std::vector<uint8_t> read_rom(const char* name, size_t size) {
    if (g_rom_dir.empty()) return {};
    std::vector<uint8_t> d = read_file(g_rom_dir + "/" + name);
    if (d.size() != size) d.clear();
    return d;
}

std::unique_ptr<Track> open_sid(const std::string& path, int rate, int variant, std::string& err) {
    std::unique_ptr<SidTrack> t(new SidTrack());
    t->name = basename_of(path);
    t->kernal = read_rom("kernal", 8192);
    t->basic = read_rom("basic", 8192);
    t->chargen = read_rom("chargen", 4096);
    t->engine.setRoms(t->kernal.empty() ? nullptr : t->kernal.data(),
                      t->basic.empty() ? nullptr : t->basic.data(),
                      t->chargen.empty() ? nullptr : t->chargen.data());
    t->tune.reset(new SidTune(path.c_str()));
    if (!t->tune->getStatus()) {
        err = t->tune->statusString();
        return nullptr;
    }
    // 0 = reSIDfp (accurate, what the Pi build uses), 1 = reSIDfp with fast
    // sampling, 2 = the older reSID engine, 3 = reSID with fast sampling.
    bool fast = variant == 1 || variant == 3;
    if (variant >= 2) {
        auto* b = new ReSIDBuilder("trackerpals");
        t->builder.reset(b);
    } else {
        auto* b = new ReSIDfpBuilder("trackerpals");
        t->builder.reset(b);
    }
    t->builder->create(t->engine.info().maxsids());
    if (!t->builder->getStatus()) {
        err = t->builder->error();
        return nullptr;
    }
    SidConfig cfg = t->engine.config();
    cfg.frequency = static_cast<uint_least32_t>(rate);
    cfg.samplingMethod = SidConfig::INTERPOLATE;
    cfg.fastSampling = fast;
    cfg.playback = SidConfig::STEREO;
    cfg.sidEmulation = t->builder.get();
    if (!t->engine.config(cfg)) {
        err = t->engine.error();
        return nullptr;
    }
    t->tune->selectSong(0);  // 0 = the tune's own start song
    if (!t->engine.load(t->tune.get())) {
        err = t->engine.error();
        return nullptr;
    }
    return std::unique_ptr<Track>(t.release());
}

}  // namespace

const char* family_name(Family f) {
    switch (f) {
        case Family::Openmpt: return "openmpt";
        case Family::Gme: return "gme";
        case Family::Sid: return "sid";
        default: return "none";
    }
}

std::string extension_of(const std::string& path) {
    std::string name = basename_of(path);
    size_t dot = name.find_last_of('.');
    std::string ext = dot == std::string::npos ? "" : name.substr(dot + 1);
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext;
}

Family family_of(const std::string& path) {
    std::string ext = extension_of(path);
    if (ext.empty()) return Family::None;
    if (ext == "sid" || ext == "psid" || ext == "rsid") return Family::Sid;
    if (gme_identify_extension(ext.c_str())) return Family::Gme;
    if (openmpt_extensions().count(ext)) return Family::Openmpt;
    // Amiga-style prefixes such as "mod.songname".
    std::string name = basename_of(path);
    size_t dot = name.find('.');
    if (dot != std::string::npos) {
        std::string pre = name.substr(0, dot);
        std::transform(pre.begin(), pre.end(), pre.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (openmpt_extensions().count(pre)) return Family::Openmpt;
    }
    return Family::None;
}

const std::vector<std::string>& variants_of(Family f) {
    static const std::vector<std::string> mpt = {"8-tap sinc", "cubic", "linear", "none"};
    static const std::vector<std::string> gme = {"default"};
    static const std::vector<std::string> sid = {"reSIDfp", "reSIDfp fast", "reSID", "reSID fast"};
    static const std::vector<std::string> none = {};
    switch (f) {
        case Family::Openmpt: return mpt;
        case Family::Gme: return gme;
        case Family::Sid: return sid;
        default: return none;
    }
}

std::unique_ptr<Track> open_track(const std::string& path, int sample_rate, int variant,
                                  std::string& err) {
    switch (family_of(path)) {
        case Family::Openmpt: return open_openmpt(path, sample_rate, variant, err);
        case Family::Gme: return open_gme(path, sample_rate, variant, err);
        case Family::Sid: return open_sid(path, sample_rate, variant, err);
        default:
            err = "unsupported format";
            return nullptr;
    }
}

void set_sid_rom_dir(const std::string& dir) { g_rom_dir = dir; }

}  // namespace tp
