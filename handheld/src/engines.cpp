#include "engines.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <thread>

#include <csignal>

#include <gme/gme.h>
#include <libopenmpt/libopenmpt.h>
#include <sidplayfp/SidConfig.h>
#include <sidplayfp/SidInfo.h>
#include <sidplayfp/SidTune.h>
#include <sidplayfp/SidTuneInfo.h>
#include <sidplayfp/builders/resid.h>
#include <sidplayfp/builders/residfp.h>
#include <sidplayfp/sidplayfp.h>

#include "md5.h"

extern "C" {
#include <hvl/types.h>
#include <hvl/replay.h>
void hvl_play_irq(struct hvl_tune* ht);  // in replay.c, not in its header
}
#include <stsound/StSoundLibrary.h>
extern "C" {
#include <uade/uade.h>
}

#define DR_MP3_IMPLEMENTATION
#define DR_MP3_NO_STDIO_W
#include <dr_libs/dr_mp3.h>

namespace tp {

namespace {

const double kFadeSeconds = 3.0;
const double kPalClock = 985248.0;
const double kNtscClock = 1022727.0;

EngineOptions g_opts;

std::vector<uint8_t> read_file(const std::string& path, size_t limit = 64u << 20) {
    std::vector<uint8_t> data;
    std::ifstream f(path, std::ios::binary);
    if (!f) return data;
    data.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    if (data.size() > limit) data.clear();
    return data;
}

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string upper(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return s;
}

std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

// Latin-1 strings from SID and GME headers, turned into UTF-8 for the UI.
std::string latin1(const char* s, bool trimmed = true) {
    std::string out;
    if (!s) return out;
    for (const unsigned char* p = reinterpret_cast<const unsigned char*>(s); *p; ++p) {
        if (*p < 0x80) {
            out += static_cast<char>(*p);
        } else {
            out += static_cast<char>(0xC0 | (*p >> 6));
            out += static_cast<char>(0x80 | (*p & 0x3F));
        }
    }
    return trimmed ? trim(out) : out;
}

std::string take(const char* s) {  // libopenmpt strings must be freed
    std::string out = s ? s : "";
    openmpt_free_string(s);
    return trim(out);
}

const std::set<std::string>& openmpt_extensions() {
    static std::set<std::string> exts = [] {
        std::set<std::string> s;
        std::string list = take(openmpt_get_supported_extensions());
        std::stringstream ss(list);
        std::string e;
        while (std::getline(ss, e, ';'))
            if (!e.empty()) s.insert(lower(trim(e)));
        return s;
    }();
    return exts;
}

const std::set<std::string>& gme_extensions() {
    static std::set<std::string> exts = [] {
        std::set<std::string> s;
        for (const gme_type_t* t = gme_type_list(); *t; ++t) {
            std::string e = lower(gme_type_extension(*t));
            if (!e.empty()) s.insert(e);
        }
        if (s.count("vgm")) s.insert("vgz");
        if (s.count("nsf")) s.insert("nsfe");
        return s;
    }();
    return exts;
}

std::string amiga_prefix(const std::string& path) {
    std::string name = basename_of(path);
    size_t dot = name.find('.');
    return dot == std::string::npos ? "" : lower(name.substr(0, dot));
}

// ---- HVSC song lengths -------------------------------------------------

class SongLengths {
public:
    const std::vector<double>* lookup(const std::string& md5) {
        std::lock_guard<std::mutex> lock(mu_);
        if (!loaded_) load();
        auto it = table_.find(md5);
        return it == table_.end() ? nullptr : &it->second;
    }

    bool empty() {
        std::lock_guard<std::mutex> lock(mu_);
        if (!loaded_) load();
        return table_.empty();
    }

private:
    void load() {
        loaded_ = true;
        if (g_opts.songlengths.empty()) return;
        std::ifstream f(g_opts.songlengths);
        std::string line;
        while (std::getline(f, line)) {
            line = trim(line);
            if (line.empty() || line[0] == ';' || line[0] == '[') continue;
            size_t eq = line.find('=');
            if (eq == std::string::npos) continue;
            std::vector<double> times;
            std::stringstream ss(line.substr(eq + 1));
            std::string t;
            while (ss >> t) {
                t = t.substr(0, t.find('('));
                size_t colon = t.find(':');
                double secs = 0;
                if (colon != std::string::npos) secs = atoi(t.substr(0, colon).c_str()) * 60 + atof(t.substr(colon + 1).c_str());
                times.push_back(secs);
            }
            table_[lower(trim(line.substr(0, eq)))] = times;
        }
    }

    std::mutex mu_;
    bool loaded_ = false;
    std::map<std::string, std::vector<double>> table_;
};

SongLengths g_lengths;

// ---- libopenmpt --------------------------------------------------------

openmpt_module* open_module(const std::string& path, std::string& err) {
    std::vector<uint8_t> data = read_file(path);
    if (data.empty()) {
        err = "cannot read " + basename_of(path);
        return nullptr;
    }
    int error = 0;
    const char* message = nullptr;
    openmpt_module* mod = openmpt_module_create_from_memory2(data.data(), data.size(), nullptr, nullptr, nullptr,
                                                             nullptr, &error, &message, nullptr);
    std::string msg = take(message);
    if (!mod) err = "libopenmpt could not open " + basename_of(path) + (msg.empty() ? "" : ": " + msg);
    return mod;
}

// Modules and YM files always name a place to go back to, and the start is
// what they say when nobody chose one. Only a later one counts as a loop.
const double kMarkedLoop = 0.5;

double passes_length(double loop_start, double loop_end, int passes) {
    return loop_end + (passes - 1) * (loop_end - loop_start);
}

// The time in the first pass that sounds the same as `s`; `pass` counts from 0.
double first_pass_time(double s, double loop_start, double loop_end, int passes, int& pass) {
    pass = 0;
    double length = loop_end - loop_start;
    if (s < loop_end || length <= 0) return s;
    pass = std::min(passes - 1, static_cast<int>((s - loop_start) / length));
    return std::min(loop_end, s - pass * length);
}

class OpenmptSong : public Song {
public:
    OpenmptSong(openmpt_module* mod, const std::string& path, int sub, const EngineOptions& opts)
        : mod_(mod), rate_(opts.sample_rate) {
        subsong_count = std::max(1, openmpt_module_get_num_subsongs(mod));
        subsong = sub >= 0 && sub < subsong_count ? sub : 0;
        openmpt_module_select_subsong(mod, subsong);
        openmpt_module_set_render_param(mod, OPENMPT_MODULE_RENDER_INTERPOLATIONFILTER_LENGTH, opts.mpt_taps);
        format = upper(take(openmpt_module_get_metadata(mod, "type")));
        if (format.empty()) format = upper(extension_of(path));
        title = take(openmpt_module_get_metadata(mod, "title"));
        if (title.empty()) title = stem_of(path);
        std::string sub_name = take(openmpt_module_get_subsong_name(mod, subsong));
        if (subsong_count > 1 && !sub_name.empty()) title += ": " + sub_name;
        author = take(openmpt_module_get_metadata(mod, "artist"));
        duration = openmpt_module_get_duration_seconds(mod);
#if OPENMPT_API_VERSION_AT_LEAST(0, 8, 0)
        int order = openmpt_module_get_restart_order(mod, subsong);
        int row = openmpt_module_get_restart_row(mod, subsong);
        double restart = order >= 0 && row >= 0 ? openmpt_module_get_time_at_position(mod, order, row) : -1;
        if (std::isfinite(duration) && restart >= 0 && restart < duration) {
            loop_start = restart;
            loop_end = duration;
        }
#endif
        if (loop_start > kMarkedLoop) {
            loop_plays = passes_ = opts.loop_passes;
            duration = passes_length(loop_start, loop_end, passes_);
        }
        openmpt_module_set_repeat_count(mod, passes_ - 1);
        int n = openmpt_module_get_num_channels(mod);
        for (int i = 0; i < n; ++i) {
            std::string name = take(openmpt_module_get_channel_name(mod, i));
            channel_names.push_back(name.empty() ? std::to_string(i + 1) : name);
        }
    }
    ~OpenmptSong() override { openmpt_module_destroy(mod_); }

    bool loop_adjustable() const override { return loop_start > kMarkedLoop && loop_end > loop_start; }
    bool set_loop_plays(int passes) override {
        if (!loop_adjustable()) return false;
        change_passes(passes);
        passes_ = passes;
        openmpt_module_set_repeat_count(mod_, passes - 1);
        return true;
    }

    int render(int16_t* out, int frames) override {
        int done = 0;
        while (done < frames) {
            size_t n = openmpt_module_read_interleaved_stereo(mod_, rate_, static_cast<size_t>(frames - done), out + 2 * done);
            if (n == 0) break;
            done += static_cast<int>(n);
        }
        return done;
    }

    // libopenmpt keeps counting up while it repeats, but can only be sent to a
    // time in the first pass.
    double position() override { return offset_ + openmpt_module_get_position_seconds(mod_); }
    void seek(double s) override {
        s = std::max(0.0, s);
        int pass = 0;
        double at = s;
        if (passes_ > 1) at = first_pass_time(s, loop_start, loop_end, passes_, pass);
        openmpt_module_set_repeat_count(mod_, passes_ - 1 - pass);
        openmpt_module_set_position_seconds(mod_, at);
        offset_ = s - at;
    }

    void channel_levels(std::vector<float>& out) override {
        out.resize(channel_names.size());
        for (size_t i = 0; i < out.size(); ++i)
            out[i] = std::min(1.0f, openmpt_module_get_current_channel_vu_mono(mod_, static_cast<int32_t>(i)));
    }

    bool can_scrub() const override { return true; }

    bool step_rows(int delta, bool again) override {
        int order = openmpt_module_get_current_order(mod_), row = openmpt_module_get_current_row(mod_);
        // Each step plays a moment of its row, which can reach the next row: going on
        // from the one stepped to keeps a held stick going back, not creeping forward.
        if (again && step_order_ >= 0) order = step_order_, row = step_row_;
        row += delta;
        int orders = openmpt_module_get_num_orders(mod_);
        auto rows_of = [&](int o) { return openmpt_module_get_pattern_num_rows(mod_, openmpt_module_get_order_pattern(mod_, o)); };
        while (row < 0 && order > 0) row += rows_of(--order);
        while (order < orders && row >= rows_of(order)) row -= rows_of(order++);
        if (order >= orders || row < 0) return false;
        openmpt_module_set_position_order_row(mod_, order, row);
        step_order_ = order;
        step_row_ = row;
        return true;
    }
    int step_order_ = -1, step_row_ = 0;

    void set_tempo_factor(double factor) override { openmpt_module_ctl_set_floatingpoint(mod_, "play.tempo_factor", factor); }
    double tempo_bpm() override { return openmpt_module_get_current_tempo2(mod_); }

    // libopenmpt writes instrument numbers in decimal, from 1.
    std::string instrument_name(const std::string& cell) const override {
        size_t sp = cell.find(' ');
        if (sp == std::string::npos) return "";
        int n = 0;
        size_t i = sp + 1;
        for (; i < cell.size() && cell[i] >= '0' && cell[i] <= '9'; ++i) n = n * 10 + (cell[i] - '0');
        if (i == sp + 1 || n <= 0) return "";
        bool instruments = openmpt_module_get_num_instruments(mod_) > 0;
        int count = instruments ? openmpt_module_get_num_instruments(mod_) : openmpt_module_get_num_samples(mod_);
        if (n > count) return "";
        return trim(take(instruments ? openmpt_module_get_instrument_name(mod_, n - 1) : openmpt_module_get_sample_name(mod_, n - 1)));
    }

    bool pattern_window(int before, int after, PatternWindow& out) override {
        int pattern = openmpt_module_get_current_pattern(mod_);
        int row = openmpt_module_get_current_row(mod_);
        const auto& rows = pattern_rows(pattern);
        if (rows.empty()) return false;
        int first = std::max(0, row - before);
        int last = std::min(static_cast<int>(rows.size()), row + after + 1);
        out.pattern = pattern;
        out.current_row = row;
        out.first_row = first;
        out.rows.assign(rows.begin() + first, rows.begin() + std::max(first, last));
        return true;
    }

private:
    const std::vector<std::vector<std::string>>& pattern_rows(int pattern) {
        auto it = cache_.find(pattern);
        if (it != cache_.end()) return it->second;
        if (cache_.size() > 16) cache_.clear();
        auto& rows = cache_[pattern];
        int n_rows = openmpt_module_get_pattern_num_rows(mod_, pattern);
        int n_ch = static_cast<int>(channel_names.size());
        rows.resize(static_cast<size_t>(std::max(0, n_rows)));
        for (int r = 0; r < n_rows; ++r) {
            rows[r].resize(n_ch);
            for (int c = 0; c < n_ch; ++c)
                rows[r][c] = take(openmpt_module_format_pattern_row_channel(mod_, pattern, r, c, 0, 1));
        }
        return rows;
    }

    openmpt_module* mod_;
    int passes_ = 1;       // how often the loop plays in all
    double offset_ = 0;    // seconds of repeats skipped by a seek
    int rate_;
    std::map<int, std::vector<std::vector<std::string>>> cache_;
};

bool probe_openmpt(const std::string& path, Probe& p, std::string& err) {
    openmpt_module* mod = open_module(path, err);
    if (!mod) return false;
    int count = std::max(1, openmpt_module_get_num_subsongs(mod));
    for (int i = 0; i < count; ++i) {
        openmpt_module_select_subsong(mod, i);
        p.subsongs.push_back({i, take(openmpt_module_get_subsong_name(mod, i)), openmpt_module_get_duration_seconds(mod)});
    }
    p.format = upper(take(openmpt_module_get_metadata(mod, "type")));
    if (p.format.empty()) p.format = upper(extension_of(path));
    p.title = take(openmpt_module_get_metadata(mod, "title"));
    p.author = take(openmpt_module_get_metadata(mod, "artist"));
    p.channels = openmpt_module_get_num_channels(mod);
    openmpt_module_destroy(mod);
    return true;
}

// ---- Game_Music_Emu ----------------------------------------------------

struct GmeTrackInfo {
    int length = -1, intro = -1, loop = -1;
    std::string game, song, author;
};

GmeTrackInfo gme_info(Music_Emu* emu, int track) {
    GmeTrackInfo out;
    gme_info_t* i = nullptr;
    if (!gme_track_info(emu, &i, track) && i) {
        out.length = i->length;
        out.intro = i->intro_length;
        out.loop = i->loop_length;
        out.game = latin1(i->game);
        out.song = latin1(i->song);
        out.author = latin1(i->author);
        gme_free_info(i);
    }
    return out;
}

// How long to play a track: up to `seconds`, then `fade` more while it fades.
struct GmeLength {
    double seconds = 0, fade = kFadeSeconds;
    bool known = false;
    double total() const { return seconds + fade; }
};

GmeLength gme_length(const GmeTrackInfo& i, double fallback, int passes) {
    GmeLength out;
    out.known = true;
    if (i.loop > 0 && i.intro >= 0) out.seconds = (i.intro + static_cast<double>(passes) * i.loop) / 1000.0;
    else if (i.length > 0) out.seconds = i.length / 1000.0;
    else {
        out.known = false;
        out.seconds = fallback;
    }
    return out;
}

GmeLength gme_length(const M3uTrack& t, double fallback, int passes) {
    GmeLength out;
    out.known = t.length > 0;
    out.seconds = out.known ? t.length : fallback;
    if (t.loop > 0) out.seconds += t.loop * (passes - 1);
    if (t.fade >= 0) out.fade = t.fade;
    return out;
}

// Where each entry of a track list is in the file. Entries the file doesn't
// have are left out.
std::vector<std::pair<int, M3uTrack>> gme_listed(Music_Emu* emu, const M3u& m3u) {
    std::vector<std::pair<int, M3uTrack>> out;
    // As in Game_Music_Emu: decimal numbers count from 1, except for KSS.
    bool from_one = std::strcmp(gme_type_extension(gme_type(emu)), "KSS") != 0;
    int count = gme_track_count(emu);
    for (auto& t : m3u.tracks) {
        int raw = t.number - (t.decimal && from_one ? 1 : 0);
        if (raw >= 0 && raw < count) out.push_back({raw, t});
    }
    return out;
}

std::string gme_format(Music_Emu* emu, const std::string& path) {
    std::string f = upper(gme_type_extension(gme_type(emu)));
    return f.empty() ? upper(extension_of(path)) : f;
}

class GmeSong : public Song {
public:
    explicit GmeSong(Music_Emu* emu) : emu_(emu) {}
    ~GmeSong() override {
        gme_delete(emu_);
        gme_delete(meter_);
    }

    // The library only gives the finished mix, so how loud each channel is comes
    // from a second copy of the tune that keeps the channels apart and is never
    // heard. SPC, GYM and VGM can't do that, and have no levels.
    void start_meter(const std::string& path, int track) {
#if GME_VERSION < 0x000604
        // Up to 0.6.3 it mixes neighbouring channels up.
        (void)path, (void)track;
        return;
#endif
        meter_ = gme_new_emu_multi_channel(gme_type(emu_), rate);
        if (!meter_) return;
        if (!gme_multi_channel(meter_) || gme_load_file(meter_, path.c_str()) || gme_start_track(meter_, track)) {
            gme_delete(meter_);
            meter_ = nullptr;
            return;
        }
        gme_ignore_silence(meter_, 1);
        levels_.assign(static_cast<size_t>(gme_voice_count(meter_)), 0.0f);
    }

    void channel_levels(std::vector<float>& out) override { out = levels_; }

    bool loop_adjustable() const override { return loop_start >= 0 && loop_end > loop_start; }
    bool set_loop_plays(int passes) override {
        if (!loop_adjustable()) return false;
        change_passes(passes);
        return true;
    }

    int render(int16_t* out, int frames) override {
        if (gme_track_ended(emu_)) return 0;
        double start = position();
        frames = static_cast<int>(std::max(0.0, std::min<double>(frames, (duration - start) * rate)));
        if (frames == 0 || gme_play(emu_, frames * 2, out)) return 0;
        measure(frames);
        if (fade > 0 && start + static_cast<double>(frames) / rate > duration - fade) {
            for (int i = 0; i < frames; ++i) {
                double left = duration - start - static_cast<double>(i) / rate;
                double g = std::min(1.0, std::max(0.0, left / fade));
                out[2 * i] = static_cast<int16_t>(out[2 * i] * g);
                out[2 * i + 1] = static_cast<int16_t>(out[2 * i + 1] * g);
            }
        }
        return frames;
    }
    double position() override { return gme_tell(emu_) / 1000.0; }
    void seek(double s) override {
        int ms = static_cast<int>(std::max(0.0, s) * 1000);
        gme_seek(emu_, ms);
        if (meter_) gme_seek(meter_, ms);
    }

    int rate = 48000;
    double fade = 0;

private:
    static const int kPairs = 8;  // stereo pairs; a tune with more channels shares them

    void measure(int frames) {
        if (!meter_) return;
        apart_.resize(static_cast<size_t>(frames) * kPairs * 2);
        if (gme_play(meter_, static_cast<int>(apart_.size()), apart_.data())) return;
        for (size_t v = 0; v < levels_.size(); ++v) {
            int low = 32767, high = -32768;
            for (size_t i = v % kPairs * 2; i < apart_.size(); i += kPairs * 2)
                for (size_t side = 0; side < 2; ++side) {
                    low = std::min<int>(low, apart_[i + side]);
                    high = std::max<int>(high, apart_[i + side]);
                }
            // One channel at full volume swings by about 13000. Fall slowly, as a
            // piece can be shorter than one wave of a low note.
            levels_[v] = std::max(std::min(1.0f, (high - low) / 13000.0f), levels_[v] * 0.9f);
        }
    }

    Music_Emu* emu_;
    Music_Emu* meter_ = nullptr;
    std::vector<int16_t> apart_;
    std::vector<float> levels_;
};

std::unique_ptr<Song> open_gme(const std::string& path, int sub, const EngineOptions& opts, const M3u& m3u, std::string& err) {
    Music_Emu* emu = nullptr;
    if (gme_err_t e = gme_open_file(path.c_str(), &emu, opts.sample_rate)) {
        err = "Game_Music_Emu could not open " + basename_of(path) + ": " + e;
        return nullptr;
    }
    std::unique_ptr<GmeSong> s(new GmeSong(emu));
    auto listed = gme_listed(emu, m3u);
    s->rate = opts.sample_rate;
    s->subsong_count = listed.empty() ? std::max(1, gme_track_count(emu)) : static_cast<int>(listed.size());
    s->subsong = sub >= 0 && sub < s->subsong_count ? sub : 0;
    int track = listed.empty() ? s->subsong : listed[s->subsong].first;
    GmeTrackInfo info = gme_info(emu, track);
    GmeLength length = gme_length(info, opts.default_seconds, opts.loop_passes);
    if (info.loop > 0 && info.intro >= 0) {
        s->loop_start = info.intro / 1000.0;
        s->loop_end = (info.intro + info.loop) / 1000.0;
        s->loop_plays = opts.loop_passes;
    }
    if (!listed.empty()) {
        const M3uTrack& t = listed[s->subsong].second;
        length = gme_length(t, opts.default_seconds, opts.loop_passes);
        s->loop_plays = t.loop > 0 ? opts.loop_passes : 1;
        info.song = t.title;
        if (!m3u.game.empty()) info.game = m3u.game;
        if (!m3u.composer.empty()) info.author = m3u.composer;
        else if (!m3u.artist.empty()) info.author = m3u.artist;
        if (t.loop > 0) {
            s->loop_start = t.length - t.loop;
            s->loop_end = t.length;
        }
        // The list says how long it is, so a quiet passage isn't the end.
        if (length.known) gme_ignore_silence(emu, 1);
    }
    if (gme_err_t e = gme_start_track(emu, track)) {
        err = std::string("could not start the track: ") + e;
        return nullptr;
    }
    s->start_meter(path, track);
    s->duration = length.total();
    s->fade = length.fade;
    s->format = gme_format(emu, path);
    std::string base = info.game.empty() ? stem_of(path) : info.game;
    if (!info.song.empty()) s->title = info.song != base ? base + ": " + info.song : base;
    else if (s->subsong_count > 1) s->title = base + " #" + std::to_string(s->subsong + 1);
    else s->title = base;
    s->author = info.author;
    for (int i = 0; i < gme_voice_count(emu); ++i) {
        std::string n = latin1(gme_voice_name(emu, i));
        s->channel_names.push_back(n.empty() ? std::to_string(i + 1) : n);
    }
    return std::unique_ptr<Song>(s.release());
}

bool probe_gme(const std::string& path, const M3u& m3u, Probe& p, std::string& err) {
    Music_Emu* emu = nullptr;
    if (gme_err_t e = gme_open_file(path.c_str(), &emu, g_opts.sample_rate)) {
        err = e;
        return false;
    }
    GmeTrackInfo first = gme_info(emu, 0);
    p.format = gme_format(emu, path);
    p.title = first.game;
    p.author = first.author;
    p.channels = gme_voice_count(emu);
    auto listed = gme_listed(emu, m3u);
    for (size_t i = 0; i < listed.size(); ++i) {
        GmeLength length = gme_length(listed[i].second, g_opts.default_seconds, g_opts.loop_passes);
        SubsongInfo sub;
        sub.index = static_cast<int>(i);
        sub.title = listed[i].second.title;
        sub.duration = length.known ? length.total() : 0;
        sub.number = listed[i].first;
        p.subsongs.push_back(sub);
    }
    if (!listed.empty()) {
        if (!m3u.game.empty()) p.title = m3u.game;
        if (!m3u.composer.empty()) p.author = m3u.composer;
        else if (!m3u.artist.empty()) p.author = m3u.artist;
        gme_delete(emu);
        return true;
    }
    int count = std::max(1, gme_track_count(emu));
    for (int i = 0; i < count; ++i) {
        GmeTrackInfo info = i == 0 ? first : gme_info(emu, i);
        GmeLength length = gme_length(info, g_opts.default_seconds, g_opts.loop_passes);
        SubsongInfo sub;
        sub.index = i;
        sub.title = info.song;
        sub.duration = length.known ? length.total() : 0;
        p.subsongs.push_back(sub);
    }
    gme_delete(emu);
    return true;
}

// ---- libsidplayfp ------------------------------------------------------

std::vector<uint8_t> read_rom(const std::string& dir, const char* name, size_t size) {
    if (dir.empty()) return {};
    std::vector<uint8_t> d = read_file(dir + "/" + name);
    if (d.size() != size) d.clear();
    return d;
}

class SidSong : public Song {
public:
    sidplayfp engine;
    std::unique_ptr<sidbuilder> builder;
    std::unique_ptr<SidTune> tune;
    std::vector<uint8_t> kernal, basic, chargen;
    int rate = 48000;
    int chips = 1;
    double clock = kPalClock;
    double fade = 0;
    long frames_out = 0;
    std::vector<float> levels;

    double seconds() const { return static_cast<double>(frames_out) / rate; }

    int render(int16_t* out, int frames) override {
        long remaining = static_cast<long>((duration - seconds()) * rate);
        frames = static_cast<int>(std::max(0L, std::min<long>(frames, remaining)));
        if (frames == 0) return 0;
        int got = static_cast<int>(engine.play(out, static_cast<uint_least32_t>(frames * 2)) / 2);
        double start = seconds();
        frames_out += got;
        if (listen) watch_silence(out, got);
        if (fade > 0 && seconds() > duration - fade) {
            for (int i = 0; i < got; ++i) {
                double t = start + static_cast<double>(i) / rate;
                double g = std::min(1.0, std::max(0.0, (duration - t) / fade));
                out[2 * i] = static_cast<int16_t>(out[2 * i] * g);
                out[2 * i + 1] = static_cast<int16_t>(out[2 * i + 1] * g);
            }
        }
        return got;
    }

    // Without a known length (no Songlengths.md5 entry), a tune ends once it
    // has been quiet for kQuietSeconds: sound effects and jingles stop after a
    // second or two instead of playing the time limit. The SID's output sits on
    // a slowly moving offset, so quiet means hardly any swing within a block.
    bool listen = false;
    static constexpr double kQuietSeconds = 3.0;
    long quiet_from = 0;
    bool heard = false;
    int loudest = 0;

    void watch_silence(const int16_t* out, int got) {
        int lo = 32767, hi = -32768;
        for (int i = 0; i < got; ++i) {
            int v = (out[2 * i] + out[2 * i + 1]) / 2;
            lo = std::min(lo, v);
            hi = std::max(hi, v);
        }
        // Some chip models let a silent voice's waveform leak through faintly:
        // under 1% of the loudest so far counts as quiet.
        loudest = std::max(loudest, hi - lo);
        if (got > 0 && hi - lo > std::max(96, loudest / 100)) {
            heard = true;
            quiet_from = frames_out;
            return;
        }
        // Quiet from the start counts too, but only after three times as long.
        double quiet = static_cast<double>(frames_out - quiet_from) / rate;
        if (quiet >= (heard ? kQuietSeconds : 3 * kQuietSeconds)) {
            duration = seconds();  // the end is now; the time shown follows
            fade = 0;
        }
    }

    double position() override { return seconds(); }

    // Emulating forward is slow on a handheld, so seeking only goes back to the
    // start of the tune.
    void seek(double s) override {
        if (s < seconds()) {
            tune->selectSong(static_cast<unsigned>(subsong + 1));
            engine.load(tune.get());
            frames_out = 0;
            quiet_from = 0;
            heard = false;
            loudest = 0;
        }
    }

    struct Voice { unsigned freq, ctrl, sustain, volume; };

    void voices(std::vector<Voice>& out) {
        out.clear();
        uint8_t regs[32];
        for (int c = 0; c < chips; ++c) {
            if (!engine.getSidStatus(static_cast<unsigned>(c), regs)) {
                for (int v = 0; v < 3; ++v) out.push_back({0, 0, 0, 0});
                continue;
            }
            unsigned volume = regs[0x18] & 0x0F;
            for (int v = 0; v < 3; ++v) {
                int b = v * 7;
                out.push_back({static_cast<unsigned>(regs[b] | (regs[b + 1] << 8)), regs[b + 4],
                               static_cast<unsigned>(regs[b + 6] >> 4), volume});
            }
        }
    }

    void channel_levels(std::vector<float>& out) override {
        std::vector<Voice> vs;
        voices(vs);
        levels.resize(vs.size(), 0.0f);
        for (size_t i = 0; i < vs.size(); ++i) {
            const Voice& v = vs[i];
            if ((v.ctrl & 0x01) && (v.ctrl & 0xF0) && v.freq)
                levels[i] = std::max(0.25f, v.sustain / 15.0f) * (v.volume ? v.volume / 15.0f : 1.0f);
            else
                levels[i] *= 0.95f;  // asked for about every 10 ms
        }
        out = levels;
    }

    bool channel_notes(std::vector<std::string>& out) override {
        std::vector<Voice> vs;
        voices(vs);
        out.clear();
        for (auto& v : vs)
            out.push_back((v.ctrl & 0x01) && (v.ctrl & 0xF0) && v.freq ? note_name(v.freq * clock / 16777216.0) : "---");
        return true;
    }
};

std::unique_ptr<Song> open_sid(const std::string& path, int sub, const EngineOptions& opts, std::string& err) {
    std::unique_ptr<SidSong> s(new SidSong());
    s->rate = opts.sample_rate;
    s->kernal = read_rom(opts.rom_dir, "kernal", 8192);
    s->basic = read_rom(opts.rom_dir, "basic", 8192);
    s->chargen = read_rom(opts.rom_dir, "chargen", 4096);
    s->engine.setRoms(s->kernal.empty() ? nullptr : s->kernal.data(), s->basic.empty() ? nullptr : s->basic.data(),
                      s->chargen.empty() ? nullptr : s->chargen.data());
    s->tune.reset(new SidTune(path.c_str()));
    if (!s->tune->getStatus()) {
        err = std::string("libsidplayfp could not open ") + basename_of(path) + ": " + s->tune->statusString();
        return nullptr;
    }
    const SidTuneInfo* info = s->tune->getInfo();
    s->subsong_count = std::max(1u, info->songs());
    int def = std::max(0, static_cast<int>(info->startSong()) - 1);
    s->subsong = sub >= 0 && sub < s->subsong_count ? sub : def;
    if (opts.sid_engine >= 2) s->builder.reset(new ReSIDBuilder("trackerpals"));
    else s->builder.reset(new ReSIDfpBuilder("trackerpals"));
    s->builder->create(s->engine.info().maxsids());
    if (!s->builder->getStatus()) {
        err = s->builder->error();
        return nullptr;
    }
    SidConfig cfg = s->engine.config();
    cfg.frequency = static_cast<uint_least32_t>(opts.sample_rate);
    cfg.samplingMethod = SidConfig::INTERPOLATE;
    cfg.fastSampling = opts.sid_engine == 1 || opts.sid_engine == 3;
    cfg.playback = SidConfig::STEREO;
    cfg.sidEmulation = s->builder.get();
    if (!s->engine.config(cfg)) {
        err = s->engine.error();
        return nullptr;
    }
    s->tune->selectSong(static_cast<unsigned>(s->subsong + 1));
    if (!s->engine.load(s->tune.get())) {
        err = s->engine.error();
        return nullptr;
    }
    s->format = "SID";
    std::string base = info->numberOfInfoStrings() > 0 ? latin1(info->infoString(0)) : "";
    if (base.empty()) base = stem_of(path);
    s->title = s->subsong_count > 1 ? base + " #" + std::to_string(s->subsong + 1) : base;
    s->author = info->numberOfInfoStrings() > 1 ? latin1(info->infoString(1)) : "";
    const std::vector<double>* known = g_lengths.empty() ? nullptr : g_lengths.lookup(md5_file(path));
    if (known && s->subsong < static_cast<int>(known->size()) && (*known)[s->subsong] > 0) {
        s->duration = (*known)[s->subsong];
        s->fade = 0;
    } else {
        s->duration = opts.default_seconds + kFadeSeconds;
        s->fade = kFadeSeconds;
        s->listen = true;
    }
    s->chips = std::max(1, static_cast<int>(info->sidChips()));
    for (int c = 0; c < s->chips; ++c)
        for (int v = 0; v < 3; ++v)
            s->channel_names.push_back(s->chips == 1 ? "Voice " + std::to_string(v + 1)
                                                     : "SID" + std::to_string(c + 1) + " V" + std::to_string(v + 1));
    s->clock = info->clockSpeed() == SidTuneInfo::CLOCK_NTSC ? kNtscClock : kPalClock;
    return std::unique_ptr<Song>(s.release());
}

bool probe_sid(const std::string& path, Probe& p, std::string& err) {
    SidTune tune(path.c_str());
    if (!tune.getStatus()) {
        err = tune.statusString();
        return false;
    }
    const SidTuneInfo* info = tune.getInfo();
    int count = std::max(1u, info->songs());
    const std::vector<double>* known = g_lengths.empty() ? nullptr : g_lengths.lookup(md5_file(path));
    for (int i = 0; i < count; ++i)
        p.subsongs.push_back({i, "", known && i < static_cast<int>(known->size()) ? (*known)[i] : 0});
    p.format = "SID";
    p.title = info->numberOfInfoStrings() > 0 ? latin1(info->infoString(0)) : "";
    p.author = info->numberOfInfoStrings() > 1 ? latin1(info->infoString(1)) : "";
    p.channels = 3 * std::max(1, static_cast<int>(info->sidChips()));
    p.default_subsong = std::max(0, static_cast<int>(info->startSong()) - 1);
    return true;
}


// ---- HivelyTracker (AHX, HVL) ------------------------------------------

void hvl_init_once() {
    static std::once_flag once;
    std::call_once(once, [] { hvl_InitReplayer(); });
}

hvl_tune* hvl_open(const std::string& path, int rate) {
    hvl_init_once();
    std::vector<char> name(path.begin(), path.end());
    name.push_back('\0');
    return hvl_LoadTune(name.data(), static_cast<uint32>(rate), 2);
}

// Plays the tune's sequence without mixing any sound, to find how long it
// lasts and where it loops back to. Leaves the tune at its end.
void hvl_measure(hvl_tune* ht, int subsong, double cap, double& length, double& loop_start) {
    length = 0;
    loop_start = -1;
    if (!hvl_InitSubsong(ht, static_cast<uint32>(subsong))) return;
    double per_second = 50.0 * std::max<int>(1, ht->ht_SpeedMultiplier);
    std::vector<long> entered(ht->ht_PositionNr, -1);  // when each position first played
    if (ht->ht_PosNr < ht->ht_PositionNr) entered[ht->ht_PosNr] = 0;
    long limit = static_cast<long>(cap * per_second);
    for (long tick = 1; tick <= limit; ++tick) {
        hvl_play_irq(ht);
        if (ht->ht_Tempo == 0 && ht->ht_SongEndReached) {  // "speed 0" stops for good
            length = tick / per_second;
            return;
        }
        if (ht->ht_StepWaitFrames != 0 || !ht->ht_GetNewPosition) continue;
        int pos = ht->ht_PosNr;
        if (pos < 0 || pos >= ht->ht_PositionNr) return;
        if (ht->ht_SongEndReached) {
            length = tick / per_second;
            if (entered[pos] >= 0) loop_start = entered[pos] / per_second;
            return;
        }
        if (entered[pos] < 0) entered[pos] = tick;
    }
}

class HvlSong : public Song {
public:
    HvlSong(hvl_tune* ht, const std::string& path, int sub, const EngineOptions& opts) : ht_(ht), rate_(opts.sample_rate) {
        subsong_count = ht->ht_SubsongNr + 1;
        subsong = sub >= 0 && sub < subsong_count ? sub : 0;
        format = upper(extension_of(path));
        title = trim(ht->ht_Name);
        if (title.empty()) title = stem_of(path);
        if (subsong_count > 1) title += " #" + std::to_string(subsong + 1);
        // Songs loop forever; play until the song says it has ended, with a cap.
        cap_ = std::max(opts.default_seconds, 60.0) * 3;
        hvl_measure(ht_, subsong, cap_, duration, loop_start);
        if (loop_start >= 0) loop_end = duration;
        if (loop_start > kMarkedLoop && opts.loop_passes > 1) {
            duration = passes_length(loop_start, loop_end, opts.loop_passes);
            loop_plays = opts.loop_passes;
            repeats_ = true;
        }
        hvl_InitSubsong(ht_, static_cast<uint32>(subsong));
        for (int i = 0; i < ht->ht_Channels; ++i) channel_names.push_back(std::to_string(i + 1));
        frame_.resize(static_cast<size_t>(rate_ / 50) * 2);
    }
    ~HvlSong() override { hvl_FreeTune(ht_); }

    bool loop_adjustable() const override { return loop_start > kMarkedLoop && loop_end > loop_start; }
    bool set_loop_plays(int passes) override {
        if (!loop_adjustable()) return false;
        change_passes(passes);
        repeats_ = true;
        return true;
    }

    int render(int16_t* out, int frames) override {
        int done = 0;
        while (done < frames) {
            if (avail_ == 0) {
                if (repeats_ ? frames_out_ >= duration * rate_ : ht_->ht_SongEndReached || frames_out_ >= cap_ * rate_) break;
                hvl_DecodeFrame(ht_, reinterpret_cast<int8*>(frame_.data()), reinterpret_cast<int8*>(frame_.data() + 1), 4);
                avail_ = static_cast<int>(frame_.size() / 2);
                read_ = 0;
            }
            int n = std::min(avail_, frames - done);
            std::memcpy(out + 2 * done, frame_.data() + 2 * read_, static_cast<size_t>(n) * 4);
            done += n;
            read_ += n;
            avail_ -= n;
            frames_out_ += n;
        }
        return done;
    }

    double position() override { return static_cast<double>(frames_out_) / rate_; }

    void seek(double s) override {
        long target = static_cast<long>(std::max(0.0, s) * rate_);
        if (target < frames_out_) {
            hvl_InitSubsong(ht_, static_cast<uint32>(subsong));
            frames_out_ = 0;
            avail_ = 0;
        }
        std::vector<int16_t> scratch(4096);
        while (frames_out_ < target) {
            int n = static_cast<int>(std::min<long>(2048, target - frames_out_));
            if (render(scratch.data(), n) < n) break;
        }
    }

    void channel_levels(std::vector<float>& out) override {
        out.resize(channel_names.size());
        for (size_t i = 0; i < out.size(); ++i) out[i] = std::min(1.0f, ht_->ht_Voices[i].vc_VoiceVolume / 64.0f);
    }

    // AHX/HVL instrument numbers are hex, from 1.
    std::string instrument_name(const std::string& cell) const override {
        size_t sp = cell.find(' ');
        if (sp == std::string::npos || sp + 2 >= cell.size()) return "";
        int n = static_cast<int>(std::strtol(cell.substr(sp + 1, 2).c_str(), nullptr, 16));
        if (n <= 0 || n > ht_->ht_InstrumentNr) return "";
        return trim(ht_->ht_Instruments[n].ins_Name);
    }

    bool pattern_window(int before, int after, PatternWindow& out) override {
        int pos = ht_->ht_PosNr;
        if (pos < 0 || pos >= ht_->ht_PositionNr) return false;
        int len = std::max(1, static_cast<int>(ht_->ht_TrackLength));
        int row = std::min(std::max(0, static_cast<int>(ht_->ht_NoteNr)), len - 1);
        const hvl_position& p = ht_->ht_Positions[pos];
        int first = std::max(0, row - before);
        int last = std::min(len, row + after + 1);
        out.pattern = pos;
        out.current_row = row;
        out.first_row = first;
        out.rows.assign(static_cast<size_t>(std::max(0, last - first)), {});
        static const char* names[] = {"C-", "C#", "D-", "D#", "E-", "F-", "F#", "G-", "G#", "A-", "A#", "B-"};
        static const char hex[] = "0123456789ABCDEF";
        for (int r = first; r < last; ++r) {
            auto& cells = out.rows[r - first];
            for (int c = 0; c < ht_->ht_Channels; ++c) {
                const hvl_step& st = ht_->ht_Tracks[p.pos_Track[c]][r];
                char cell[16];
                int note = st.stp_Note ? st.stp_Note + p.pos_Transpose[c] : 0;
                if (note > 0 && note <= 60)
                    std::snprintf(cell, sizeof cell, "%s%d", names[(note - 1) % 12], (note - 1) / 12 + 1);
                else
                    std::snprintf(cell, sizeof cell, "---");
                std::string s = cell;
                s += ' ';
                if (st.stp_Instrument) { s += hex[(st.stp_Instrument >> 4) & 15]; s += hex[st.stp_Instrument & 15]; }
                else s += "..";
                s += ' ';
                if (st.stp_FX || st.stp_FXParam) {
                    s += hex[st.stp_FX & 15]; s += hex[st.stp_FXParam >> 4]; s += hex[st.stp_FXParam & 15];
                } else {
                    s += "...";
                }
                if (note == 0 && st.stp_Note == 0) s.replace(0, 3, "...");
                cells.push_back(s);
            }
        }
        return true;
    }

private:
    hvl_tune* ht_;
    int rate_;
    double cap_;
    bool repeats_ = false;  // plays past the song's end, up to `duration`
    std::vector<int16_t> frame_;
    int avail_ = 0, read_ = 0;
    long frames_out_ = 0;
};

bool probe_hvl(const std::string& path, Probe& p, std::string& err) {
    hvl_tune* ht = hvl_open(path, g_opts.sample_rate);
    if (!ht) {
        err = "not an AHX/HVL tune";
        return false;
    }
    for (int i = 0; i <= ht->ht_SubsongNr; ++i) p.subsongs.push_back({i, "", 0});
    p.format = upper(extension_of(path));
    p.title = trim(ht->ht_Name);
    p.channels = ht->ht_Channels;
    hvl_FreeTune(ht);
    return true;
}

// ---- ST-Sound (YM) -----------------------------------------------------

const double kYmClock = 2000000.0;  // Atari ST YM2149

class YmSong : public Song {
public:
    YmSong(YMMUSIC* m, const std::string& path, int rate) : m_(m), rate_(rate) {
        ymMusicInfo_t info;
        ymMusicGetInfo(m, &info);
        format = "YM";
        title = latin1(info.pSongName);
        if (title.empty() || title == "Unknown") title = stem_of(path);
        author = latin1(info.pSongAuthor);
        if (author == "Unknown") author.clear();
        duration = info.musicTimeInMs / 1000.0;
        channel_names = {"A", "B", "C"};
    }
    ~YmSong() override { ymMusicDestroy(m_); }

    bool loop_adjustable() const override { return loop_start > kMarkedLoop && loop_end > loop_start; }
    bool set_loop_plays(int passes) override {
        if (!loop_adjustable()) return false;
        change_passes(passes);
        passes_ = passes;
        repeats_ = true;
        ymMusicSetLoopMode(m_, 1);
        return true;
    }

    int render(int16_t* out, int frames) override {
        if (repeats_) frames = static_cast<int>(std::max(0L, std::min<long>(frames, static_cast<long>(duration * rate_) - frames_out_)));
        if (frames == 0 || ymMusicIsOver(m_)) return 0;
        mono_.resize(static_cast<size_t>(frames));
        if (!ymMusicCompute(m_, mono_.data(), frames)) return 0;
        for (int i = 0; i < frames; ++i) out[2 * i] = out[2 * i + 1] = mono_[i];
        frames_out_ += frames;
        return frames;
    }

    // After reading loop_start and loop_end: play the loop this often in all.
    void repeat(int passes) {
        if (passes < 2 || loop_start <= kMarkedLoop) return;
        repeats_ = true;
        loop_plays = passes_ = passes;
        duration = passes_length(loop_start, loop_end, passes);
        ymMusicSetLoopMode(m_, 1);
    }

    double position() override { return repeats_ ? static_cast<double>(frames_out_) / rate_ : ymMusicGetPos(m_) / 1000.0; }
    void seek(double s) override {
        if (!ymMusicIsSeekable(m_)) return;
        s = std::max(0.0, s);
        frames_out_ = static_cast<long>(s * rate_);
        int pass = 0;
        if (repeats_) s = first_pass_time(s, loop_start, loop_end, passes_, pass);
        ymMusicSeek(m_, static_cast<ymu32>(s * 1000));
    }

    void channel_levels(std::vector<float>& out) override {
        out.resize(3);
        for (int c = 0; c < 3; ++c) {
            int v = ymMusicGetRegister(m_, 8 + c);
            out[c] = (v & 0x10) ? 1.0f : (v & 0x0F) / 15.0f;
        }
    }

    bool channel_notes(std::vector<std::string>& out) override {
        out.clear();
        int mixer = ymMusicGetRegister(m_, 7);
        for (int c = 0; c < 3; ++c) {
            int period = ymMusicGetRegister(m_, c * 2) | ((ymMusicGetRegister(m_, c * 2 + 1) & 0x0F) << 8);
            int vol = ymMusicGetRegister(m_, 8 + c);
            bool tone = !(mixer & (1 << c));
            out.push_back(tone && period && (vol & 0x1F) ? note_name(kYmClock / (16.0 * period)) : "---");
        }
        return true;
    }

private:
    YMMUSIC* m_;
    int rate_, passes_ = 1;
    bool repeats_ = false;
    long frames_out_ = 0;
    std::vector<ymsample> mono_;
};

YMMUSIC* ym_open(const std::string& path, int rate, std::string& err) {
    YMMUSIC* m = ymMusicCreateWithRate(rate);
    if (!ymMusicLoad(m, path.c_str())) {
        err = std::string("ST-Sound could not open ") + basename_of(path) + ": " + ymMusicGetLastError(m);
        ymMusicDestroy(m);
        return nullptr;
    }
    return m;
}

// ST-Sound keeps the loop frame to itself, so let a second copy of the tune
// run past its end and see where it lands.
double ym_loop_start(const std::string& path, int rate) {
    std::string err;
    YMMUSIC* m = ym_open(path, rate, err);
    if (!m) return -1;
    double found = -1;
    ymMusicInfo_t info;
    ymMusicGetInfo(m, &info);
    ymMusicSetLoopMode(m, 1);
    ymMusicPlay(m);
    if (ymMusicIsSeekable(m) && info.musicTimeInMs > 200) {
        ymMusicSeek(m, info.musicTimeInMs - 100);
        std::vector<ymsample> frame(static_cast<size_t>(rate / 50));  // one 50 Hz player frame
        ymu32 last = ymMusicGetPos(m);
        for (int i = 0; i < 20; ++i) {
            ymMusicCompute(m, frame.data(), static_cast<ymint>(frame.size()));
            ymu32 pos = ymMusicGetPos(m);
            if (pos < last) {  // this frame has played, so the loop starts one before
                found = pos > 20 ? (pos - 20) / 1000.0 : 0;
                break;
            }
            last = pos;
        }
    }
    ymMusicDestroy(m);
    return found;
}

std::unique_ptr<Song> open_ym(const std::string& path, const EngineOptions& opts, std::string& err) {
    YMMUSIC* m = ym_open(path, opts.sample_rate, err);
    if (!m) return nullptr;
    ymMusicSetLoopMode(m, 0);
    ymMusicPlay(m);
    std::unique_ptr<YmSong> s(new YmSong(m, path, opts.sample_rate));
    s->loop_start = ym_loop_start(path, opts.sample_rate);
    if (s->loop_start >= 0) s->loop_end = s->duration;
    s->repeat(opts.loop_passes);
    return s;
}

bool probe_ym(const std::string& path, Probe& p, std::string& err) {
    YMMUSIC* m = ym_open(path, g_opts.sample_rate, err);
    if (!m) return false;
    ymMusicInfo_t info;
    ymMusicGetInfo(m, &info);
    p.format = "YM";
    p.title = latin1(info.pSongName);
    p.author = latin1(info.pSongAuthor);
    if (p.title == "Unknown") p.title.clear();
    if (p.author == "Unknown") p.author.clear();
    p.channels = 3;
    p.subsongs.push_back({0, "", info.musicTimeInMs / 1000.0});
    ymMusicDestroy(m);
    return true;
}


// ---- UADE (Amiga formats with their own replay routines) ---------------

// The extensions (or Amiga-style prefixes) sent to UADE. Only formats no other
// engine plays, and not ones that also name other kinds of files.
const std::set<std::string>& uade_extensions() {
    static const std::set<std::string> exts = {
        "abk", "amad", "aon", "aon4", "aon8", "ash", "bds", "bp", "bp3", "bss", "core", "cus", "cust", "custom",
        "dln", "dm", "dm1", "dm2", "dmu", "dmu2", "dsr", "dum", "dw", "dwold", "emod", "emul", "ems", "fc", "fc13",
        "fc14", "fc3", "fc4", "fcm", "fp", "fred", "glue", "gm", "gray", "hip", "hip7", "hipc", "hot", "hp", "hpc",
        "hrt", "ims", "jam", "jc", "jmf", "jp", "jpn", "jpnd", "kef", "kh", "kim", "kris", "lme", "ma", "mcmd", "mcr",
        "mdat", "mfp", "mk2", "mkii", "ml", "mms", "mok", "mon", "mon_old", "mso", "mug", "mug2", "ntp", "osp", "pap",
        "pha", "psa", "psf", "pt", "qpa", "rh", "rho", "rj", "rjp", "s7g", "sas", "scn", "scr", "sct", "sdc", "sdr",
        "sid1", "sid2", "sjs", "skt", "smn", "smod", "sndmon", "soc", "sog", "sonic", "st", "sun", "syn", "synmod",
        "tf", "tfmx", "tfx", "thn", "thx", "tits", "tme", "trc", "tro", "tronic", "ufo", "vss", "zen"};
    return exts;
}

// Names some collections use that UADE's list of players doesn't know. UADE
// looks inside the file first; these are what to call it if that fails.
const char* uade_alias(const std::string& ext) {
    if (ext == "hp") return "hip";
    if (ext == "hpc") return "hipc";
    return nullptr;
}

// One helper program per state. A spare one is kept, so the next UADE tune
// starts without waiting for it.
class UadeHost {
public:
    static UadeHost& get() {
        static UadeHost* host = new UadeHost();  // never freed: songs may outlive static destructors
        return *host;
    }

    uade_state* take(std::string& err) {
        {
            std::lock_guard<std::mutex> lock(mu_);
            if (!spare_.empty()) {
                uade_state* s = spare_.back();
                spare_.pop_back();
                return s;
            }
        }
        uade_state* s = create();
        if (!s) err = "UADE could not start (is the uade folder next to the player?)";
        return s;
    }

    // A state that played and stopped cleanly. Only one is kept.
    void give(uade_state* s) {
        std::lock_guard<std::mutex> lock(mu_);
        if (spare_.empty()) spare_.push_back(s);
        else uade_cleanup_state(s);
    }

    void prepare() {
        std::lock_guard<std::mutex> lock(mu_);
        if (!spare_.empty() || starting_ || g_opts.uade_dir.empty()) return;
        starting_ = true;
        if (worker_.joinable()) worker_.join();
        worker_ = std::thread([this] {
            uade_state* s = create();
            std::lock_guard<std::mutex> lock(mu_);
            starting_ = false;
            if (s && spare_.empty()) spare_.push_back(s);
            else if (s) uade_cleanup_state(s);
        });
    }

    void release() {
        std::vector<uade_state*> spare;
        {
            std::lock_guard<std::mutex> lock(mu_);
            spare.swap(spare_);
        }
        for (auto* s : spare) uade_cleanup_state(s);
    }

private:
    static uade_state* create() {
        const EngineOptions& o = g_opts;
        if (o.uade_dir.empty()) return nullptr;
        uade_config* c = uade_new_config();
        if (!c) return nullptr;
        std::string core = o.uade_dir + "/uadecore", rate = std::to_string(o.sample_rate);
        uade_config_set_option(c, UC_BASE_DIR, o.uade_dir.c_str());
        uade_config_set_option(c, UC_UADECORE_FILE, core.c_str());
        uade_config_set_option(c, UC_FREQUENCY, rate.c_str());
        uade_config_set_option(c, UC_ONE_SUBSONG, nullptr);  // the player moves between subsongs itself
        // The player decides how long a tune plays; UADE still ends one that falls silent.
        uade_config_set_option(c, UC_TIMEOUT_VALUE, "-1");
        uade_config_set_option(c, UC_SUBSONG_TIMEOUT_VALUE, "-1");
        uade_state* s = uade_new_state(c);
        free(c);
        return s;
    }

    std::mutex mu_;
    std::vector<uade_state*> spare_;
    bool starting_ = false;
    std::thread worker_;
};

// Starts `path` on a state: the default subsong, or `sub` counted from 0.
// Returns false with the state left stopped.
bool uade_start(uade_state* st, const std::string& path, int sub, std::string& err) {
    std::vector<uint8_t> data = read_file(path);
    if (data.empty()) {
        err = "can't read " + basename_of(path);
        return false;
    }
    std::string name = path;
    int r = uade_play_from_buffer(name.c_str(), data.data(), data.size(), -1, st);
    if (r == 0) {
        if (const char* alias = uade_alias(extension_of(path))) {
            name = path.substr(0, path.find_last_of('.') + 1) + alias;
            r = uade_play_from_buffer(name.c_str(), data.data(), data.size(), -1, st);
        }
    }
    if (r <= 0) {
        err = "UADE has no player for " + basename_of(path);
        return false;
    }
    const struct uade_song_info* info = uade_get_song_info(st);
    int want = info->subsongs.min + sub;
    if (sub >= 0 && want != info->subsongs.cur && want <= info->subsongs.max) {
        uade_stop(st);
        if (uade_play_from_buffer(name.c_str(), data.data(), data.size(), want, st) <= 0) {
            err = "UADE could not play subsong " + std::to_string(sub + 1);
            return false;
        }
    }
    return true;
}

class UadeSong : public Song {
public:
    UadeSong(uade_state* st, const std::string& path, const EngineOptions& opts) : st_(st), path_(path), rate_(opts.sample_rate) {
        const struct uade_song_info* info = uade_get_song_info(st);
        min_ = info->subsongs.min;
        subsong_count = std::max(1, info->subsongs.max - info->subsongs.min + 1);
        subsong = std::max(0, info->subsongs.cur - min_);
        format = label_for(path);
        format_name = trim(info->formatname);
        if (format_name.compare(0, 6, "type: ") == 0) format_name.erase(0, 6);
        if (format_name.empty()) format_name = trim(info->playername);
        title = latin1(info->modulename);
        if (title.empty()) title = stem_of(path);
        if (subsong_count > 1) title += " #" + std::to_string(subsong + 1);
        // Most of these formats can't say how long they last: play the usual time and fade out.
        if (info->duration > 0) {
            duration = info->duration;
        } else {
            duration = opts.default_seconds + kFadeSeconds;
            fade_ = kFadeSeconds;
        }
        channel_names = {"L", "R"};
    }
    ~UadeSong() override {
        if (uade_stop(st_) == 0) UadeHost::get().give(st_);
        else uade_cleanup_state(st_);
    }

    int render(int16_t* out, int frames) override {
        long end = static_cast<long>(duration * rate_);
        int want = static_cast<int>(std::min<long>(frames, std::max(0L, end - frames_out_)));
        int done = 0;
        while (done < want && !ended_) {
            ssize_t n = uade_read(out + 2 * done, static_cast<size_t>(want - done) * 4, st_);
            if (n <= 0) {
                ended_ = true;
                break;
            }
            done += static_cast<int>(n / 4);
        }
        float peak[2] = {0, 0};
        for (int i = 0; i < done; ++i) {
            if (fade_ > 0) {
                double left = (end - frames_out_ - i) / static_cast<double>(rate_);
                if (left < fade_) {
                    double g = std::max(0.0, left / fade_);
                    out[2 * i] = static_cast<int16_t>(out[2 * i] * g);
                    out[2 * i + 1] = static_cast<int16_t>(out[2 * i + 1] * g);
                }
            }
            for (int c = 0; c < 2; ++c) peak[c] = std::max(peak[c], std::fabs(out[2 * i + c] / 32768.0f));
        }
        level_[0] = peak[0];
        level_[1] = peak[1];
        frames_out_ += done;
        return done;
    }

    double position() override { return static_cast<double>(frames_out_) / rate_; }

    // UADE can only play forward: going back starts the tune again.
    void seek(double s) override {
        long target = static_cast<long>(std::max(0.0, std::min(s, duration)) * rate_);
        if (target < frames_out_) {
            std::string err;
            uade_stop(st_);
            if (!uade_start(st_, path_, subsong, err)) {
                ended_ = true;
                return;
            }
            frames_out_ = 0;
            ended_ = false;
        }
        std::vector<int16_t> scratch(8192);
        while (frames_out_ < target && !ended_) {
            ssize_t n = uade_read(scratch.data(), static_cast<size_t>(std::min<long>(4096, target - frames_out_)) * 4, st_);
            if (n <= 0) ended_ = true;
            else frames_out_ += n / 4;
        }
    }

    void channel_levels(std::vector<float>& out) override { out.assign(level_, level_ + 2); }

private:
    uade_state* st_;
    std::string path_;
    int rate_, min_ = 0;
    long frames_out_ = 0;
    double fade_ = 0;
    bool ended_ = false;
    float level_[2] = {0, 0};
};

std::unique_ptr<Song> open_uade(const std::string& path, int subsong, const EngineOptions& opts, std::string& err) {
    uade_state* st = UadeHost::get().take(err);
    if (!st) return nullptr;
    if (!uade_start(st, path, subsong, err)) {
        UadeHost::get().give(st);
        return nullptr;
    }
    return std::unique_ptr<Song>(new UadeSong(st, path, opts));
}

bool probe_uade(const std::string& path, Probe& p, std::string& err) {
    uade_state* st = UadeHost::get().take(err);
    if (!st) return false;
    if (!uade_start(st, path, -1, err)) {
        UadeHost::get().give(st);
        return false;
    }
    const struct uade_song_info* info = uade_get_song_info(st);
    int count = std::max(1, info->subsongs.max - info->subsongs.min + 1);
    for (int i = 0; i < count; ++i) p.subsongs.push_back({i, "", 0});
    p.default_subsong = std::max(0, std::min(count - 1, info->subsongs.def - info->subsongs.min));
    p.format = label_for(path);
    p.title = latin1(info->modulename);
    p.channels = 4;
    if (uade_stop(st) == 0) UadeHost::get().give(st);
    else uade_cleanup_state(st);
    return true;
}

// ---- MP3 (dr_mp3) ------------------------------------------------------

// Title and artist from ID3v2 (2.3 and 2.4: TIT2, TPE1) or ID3v1.
std::string id3_text(const uint8_t* p, size_t n) {
    if (n < 1) return "";
    int enc = p[0];
    std::string out;
    if (enc == 0) {  // Latin-1
        for (size_t i = 1; i < n && p[i]; ++i) {
            uint8_t c = p[i];
            if (c < 0x80) out += static_cast<char>(c);
            else { out += static_cast<char>(0xC0 | (c >> 6)); out += static_cast<char>(0x80 | (c & 0x3F)); }
        }
    } else if (enc == 3) {  // UTF-8
        for (size_t i = 1; i < n && p[i]; ++i) out += static_cast<char>(p[i]);
    } else {  // UTF-16 with or without BOM; keep the Basic Multilingual Plane
        size_t i = 1;
        bool be = enc == 2;
        if (enc == 1 && n >= 3) {
            be = p[1] == 0xFE && p[2] == 0xFF;
            i = 3;
        }
        for (; i + 1 < n; i += 2) {
            unsigned c = be ? (p[i] << 8 | p[i + 1]) : (p[i + 1] << 8 | p[i]);
            if (!c) break;
            if (c < 0x80) out += static_cast<char>(c);
            else if (c < 0x800) { out += static_cast<char>(0xC0 | (c >> 6)); out += static_cast<char>(0x80 | (c & 0x3F)); }
            else if (c < 0xD800 || c > 0xDFFF) {
                out += static_cast<char>(0xE0 | (c >> 12));
                out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
                out += static_cast<char>(0x80 | (c & 0x3F));
            }
        }
    }
    return trim(out);
}

void read_id3(const std::string& path, std::string& title, std::string& artist, std::string* comment = nullptr) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return;
    uint8_t h[10];
    if (f.read(reinterpret_cast<char*>(h), 10) && h[0] == 'I' && h[1] == 'D' && h[2] == '3' && (h[3] == 3 || h[3] == 4)) {
        size_t size = (h[6] & 0x7F) << 21 | (h[7] & 0x7F) << 14 | (h[8] & 0x7F) << 7 | (h[9] & 0x7F);
        size = std::min<size_t>(size, 1u << 20);
        std::vector<uint8_t> tag(size);
        f.read(reinterpret_cast<char*>(tag.data()), static_cast<std::streamsize>(size));
        size_t pos = 0;
        while (pos + 10 <= tag.size() && tag[pos]) {
            std::string id(reinterpret_cast<char*>(&tag[pos]), 4);
            const uint8_t* s = &tag[pos + 4];
            size_t len = h[3] == 4 ? ((s[0] & 0x7F) << 21 | (s[1] & 0x7F) << 14 | (s[2] & 0x7F) << 7 | (s[3] & 0x7F))
                                   : (static_cast<size_t>(s[0]) << 24 | s[1] << 16 | s[2] << 8 | s[3]);
            if (pos + 10 + len > tag.size()) break;
            if (id == "TIT2" && title.empty()) title = id3_text(&tag[pos + 10], len);
            if (id == "TPE1" && artist.empty()) artist = id3_text(&tag[pos + 10], len);
            if (comment && comment->empty() && id == "COMM" && len > 5) {
                // encoding, language (3), description, terminator, then the text
                const uint8_t* d = &tag[pos + 10];
                size_t wide = d[0] == 1 || d[0] == 2 ? 2 : 1, i = 4;
                while (i + wide <= len && (d[i] || (wide == 2 && d[i + 1]))) i += wide;
                i += wide;
                if (i < len) {
                    std::vector<uint8_t> text(d + i, d + len);
                    text.insert(text.begin(), d[0]);
                    *comment = id3_text(text.data(), text.size());
                }
            }
            pos += 10 + len;
        }
    }
    if (!title.empty() && !(comment && comment->empty())) return;
    f.clear();
    f.seekg(-128, std::ios::end);
    char v1[128];
    if (f.read(v1, 128) && v1[0] == 'T' && v1[1] == 'A' && v1[2] == 'G') {
        if (title.empty()) title = latin1(std::string(v1 + 3, 30).c_str());
        if (comment && comment->empty()) *comment = latin1(std::string(v1 + 97, 30).c_str());
        if (artist.empty()) artist = latin1(std::string(v1 + 33, 30).c_str());
    }
}

class Mp3Song : public Song {
public:
    Mp3Song(const std::string& path, int rate) : rate_(rate) {
        ok_ = drmp3_init_file(&mp3_, path.c_str(), nullptr);
        if (!ok_) return;
        format = "MP3";
        read_id3(path, title, author);
        if (title.empty()) title = stem_of(path);
        total_ = drmp3_get_pcm_frame_count(&mp3_);
        drmp3_seek_to_pcm_frame(&mp3_, 0);
        duration = mp3_.sampleRate ? static_cast<double>(total_) / mp3_.sampleRate : 0;
        channel_names = {"L", "R"};
        step_ = static_cast<double>(mp3_.sampleRate) / rate_;
    }
    ~Mp3Song() override {
        if (ok_) drmp3_uninit(&mp3_);
    }
    bool ok() const { return ok_; }

    // Linear resampling from the file's rate to the output rate.
    int render(int16_t* out, int frames) override {
        int done = 0;
        int ch = static_cast<int>(mp3_.channels);
        float peak[2] = {0, 0};
        while (done < frames) {
            while (frac_ >= 1.0) {
                if (!next_frame()) {
                    level_[0] = peak[0];
                    level_[1] = peak[1];
                    return done;
                }
                frac_ -= 1.0;
            }
            for (int c = 0; c < 2; ++c) {
                int src = ch == 1 ? 0 : c;
                float v = prev_[src] + (cur_[src] - prev_[src]) * static_cast<float>(frac_);
                out[2 * done + c] = static_cast<int16_t>(v);
                peak[c] = std::max(peak[c], std::fabs(v) / 32768.0f);
            }
            ++done;
            frac_ += step_;
            out_frames_++;
        }
        level_[0] = peak[0];
        level_[1] = peak[1];
        return done;
    }

    double position() override { return static_cast<double>(out_frames_) / rate_; }

    void seek(double s) override {
        uint64_t target = static_cast<uint64_t>(std::max(0.0, s) * mp3_.sampleRate);
        if (total_ && target >= total_) target = total_ - 1;
        drmp3_seek_to_pcm_frame(&mp3_, target);
        avail_ = pos_ = 0;
        frac_ = 1.0;
        out_frames_ = static_cast<long>(static_cast<double>(target) / step_);
    }

    void channel_levels(std::vector<float>& out) override { out.assign(level_, level_ + 2); }

private:
    bool next_frame() {
        if (pos_ >= avail_) {
            avail_ = static_cast<int>(drmp3_read_pcm_frames_s16(&mp3_, kChunk, buf_));
            pos_ = 0;
            if (avail_ <= 0) return false;
        }
        int ch = static_cast<int>(mp3_.channels);
        prev_[0] = cur_[0];
        prev_[1] = cur_[1];
        cur_[0] = buf_[pos_ * ch];
        cur_[1] = ch > 1 ? buf_[pos_ * ch + 1] : cur_[0];
        ++pos_;
        return true;
    }

    static const int kChunk = 1152;
    drmp3 mp3_;
    bool ok_ = false;
    int rate_;
    uint64_t total_ = 0;
    double step_ = 1.0, frac_ = 1.0;
    long out_frames_ = 0;
    int16_t buf_[kChunk * 2];
    int avail_ = 0, pos_ = 0;
    float prev_[2] = {0, 0}, cur_[2] = {0, 0};
    float level_[2] = {0, 0};
};

std::unique_ptr<Song> open_mp3(const std::string& path, const EngineOptions& opts, std::string& err) {
    std::unique_ptr<Mp3Song> s(new Mp3Song(path, opts.sample_rate));
    if (!s->ok()) {
        err = "not an MP3 file";
        return nullptr;
    }
    return std::unique_ptr<Song>(s.release());
}

bool probe_mp3(const std::string& path, Probe& p, std::string& err) {
    drmp3 mp3;
    if (!drmp3_init_file(&mp3, path.c_str(), nullptr)) {
        err = "not an MP3 file";
        return false;
    }
    uint64_t frames = drmp3_get_pcm_frame_count(&mp3);
    double seconds = mp3.sampleRate ? static_cast<double>(frames) / mp3.sampleRate : 0;
    drmp3_uninit(&mp3);
    p.format = "MP3";
    read_id3(path, p.title, p.author);
    p.channels = 2;
    p.subsongs.push_back({0, "", seconds});
    return true;
}

}  // namespace

void engines_init(const EngineOptions& opts) {
    g_opts = opts;
    signal(SIGPIPE, SIG_IGN);  // UADE's helper going away must not take the player with it
}

void uade_prepare() { UadeHost::get().prepare(); }
void uade_release() { UadeHost::get().release(); }
const EngineOptions& engine_options() { return g_opts; }

std::string basename_of(const std::string& path) {
    size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

std::string stem_of(const std::string& path) {
    std::string name = basename_of(path);
    size_t dot = name.find_last_of('.');
    return dot == std::string::npos || dot == 0 ? name : name.substr(0, dot);
}

std::string extension_of(const std::string& path) {
    std::string name = basename_of(path);
    size_t dot = name.find_last_of('.');
    return dot == std::string::npos ? "" : lower(name.substr(dot + 1));
}

Family family_of(const std::string& path) {
    std::string ext = extension_of(path);
    if (!ext.empty()) {
        if (ext == "sid" || ext == "psid" || ext == "rsid") return Family::Sid;
        if (ext == "ahx" || ext == "hvl") return Family::Hvl;
        if (ext == "ym") return Family::Ym;
        if (ext == "mp3") return Family::Mp3;
        if (gme_extensions().count(ext)) return Family::Gme;
        if (openmpt_extensions().count(ext)) return Family::Openmpt;
    }
    std::string pre = amiga_prefix(path);
    if (!pre.empty() && openmpt_extensions().count(pre)) return Family::Openmpt;
    if (g_opts.uade_dir.empty()) return Family::None;
    if (uade_extensions().count(ext)) return Family::Uade;
    if (!pre.empty() && uade_extensions().count(pre)) return Family::Uade;
    return Family::None;
}

std::string label_for(const std::string& path) {
    std::string ext = extension_of(path);
    Family f = family_of(path);
    if (f == Family::Openmpt && !openmpt_extensions().count(ext)) return upper(amiga_prefix(path));
    if (f == Family::Uade && !uade_extensions().count(ext)) return upper(amiga_prefix(path));
    return upper(ext);
}

std::unique_ptr<Song> open_song(const std::string& path, int subsong, std::string& err, const M3u& m3u) {
    const EngineOptions& opts = g_opts;
    switch (family_of(path)) {
        case Family::Openmpt: {
            openmpt_module* mod = open_module(path, err);
            return mod ? std::unique_ptr<Song>(new OpenmptSong(mod, path, subsong, opts)) : nullptr;
        }
        case Family::Gme: return open_gme(path, subsong, opts, m3u, err);
        case Family::Sid: return open_sid(path, subsong, opts, err);
        case Family::Hvl: {
            hvl_tune* ht = hvl_open(path, opts.sample_rate);
            if (!ht) err = "HivelyTracker could not open " + basename_of(path);
            return ht ? std::unique_ptr<Song>(new HvlSong(ht, path, subsong, opts)) : nullptr;
        }
        case Family::Ym: return open_ym(path, opts, err);
        case Family::Mp3: return open_mp3(path, opts, err);
        case Family::Uade: return open_uade(path, subsong, opts, err);
        default:
            err = "unsupported format";
            return nullptr;
    }
}

bool probe(const std::string& path, Probe& out, std::string& err, const M3u& m3u) {
    out = Probe();
    switch (family_of(path)) {
        case Family::Openmpt: return probe_openmpt(path, out, err);
        case Family::Gme: return probe_gme(path, m3u, out, err);
        case Family::Sid: return probe_sid(path, out, err);
        case Family::Hvl: return probe_hvl(path, out, err);
        case Family::Ym: return probe_ym(path, out, err);
        case Family::Mp3: return probe_mp3(path, out, err);
        case Family::Uade: return probe_uade(path, out, err);
        default:
            err = "unsupported format";
            return false;
    }
}

// ---- the Info screen ---------------------------------------------------

namespace {

// Splits into lines, drops control characters and trailing spaces, trims blank
// lines at both ends and shortens long runs of them (unused samples). Leading spaces stay: people drew with them.
std::vector<std::string> note_lines(const std::string& text) {
    std::vector<std::string> out(1);
    for (size_t i = 0; i < text.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(text[i]);
        if (c == '\r' || c == '\n') {
            if (c == '\r' && i + 1 < text.size() && text[i + 1] == '\n') ++i;
            out.emplace_back();
        } else if (c == '\t') {
            out.back() += "    ";
        } else {
            out.back() += c < 32 || c == 127 ? ' ' : text[i];
        }
    }
    for (auto& l : out) l.erase(l.find_last_not_of(' ') + 1);
    std::vector<std::string> kept;
    int blank = 0;
    for (auto& l : out) {
        blank = l.empty() ? blank + 1 : 0;
        if (blank > 2 || (l.empty() && kept.empty())) continue;
        kept.push_back(std::move(l));
    }
    while (!kept.empty() && kept.back().empty()) kept.pop_back();
    return kept;
}

void add_note(Details& d, const std::string& heading, const std::string& text) {
    auto lines = note_lines(text);
    if (!lines.empty()) d.notes.push_back({heading, std::move(lines)});
}

}  // namespace

bool read_details(const std::string& path, int subsong, Details& d, std::string& err, const M3u& m3u) {
    d = Details();
    d.family = family_of(path);
    {
        std::unique_ptr<Song> song = open_song(path, subsong, err, m3u);
        if (!song) return false;
        d.title = song->title;
        d.author = song->author;
        d.format = song->format;
        d.subsong = song->subsong;
        d.subsong_count = song->subsong_count;
        d.channels = static_cast<int>(song->channel_names.size());
        d.duration = song->duration;
        d.loop_start = song->loop_start;
        d.loop_end = song->loop_end;
        if (!song->format_name.empty()) d.format = song->format_name;
    }
    switch (d.family) {
        case Family::Openmpt: {
            openmpt_module* mod = open_module(path, err);
            if (!mod) return false;
            auto meta = [mod](const char* key) { return take(openmpt_module_get_metadata(mod, key)); };
            auto raw = [](const char* text) {  // take(), but keeping the spaces artists lined things up with
                std::string out = text ? text : "";
                openmpt_free_string(text);
                return out;
            };
            std::string name = meta("type_long");
            if (!name.empty()) d.format = name;
            d.made_with = meta("tracker");
            d.saved = meta("date").substr(0, 10);
            add_note(d, "Song message", raw(openmpt_module_get_metadata(mod, "message_raw")));
            std::string names;
            for (int i = 0; i < openmpt_module_get_num_instruments(mod); ++i)
                names += raw(openmpt_module_get_instrument_name(mod, i)) + "\n";
            add_note(d, "Instrument names", names);
            names.clear();
            for (int i = 0; i < openmpt_module_get_num_samples(mod); ++i)
                names += raw(openmpt_module_get_sample_name(mod, i)) + "\n";
            add_note(d, "Sample names", names);
            openmpt_module_destroy(mod);
            break;
        }
        case Family::Gme: {
            Music_Emu* emu = nullptr;
            if (gme_open_file(path.c_str(), &emu, gme_info_only)) break;
            gme_info_t* i = nullptr;
            auto listed = gme_listed(emu, m3u);
            int track = listed.empty() ? d.subsong : listed[static_cast<size_t>(d.subsong)].first;
            if (!gme_track_info(emu, &i, track) && i) {
                d.system = latin1(i->system);
                d.copyright = latin1(i->copyright);
                add_note(d, "Comment", latin1(i->comment, false));
                add_note(d, "Ripped by", latin1(i->dumper));
                gme_free_info(i);
            }
            if (!listed.empty()) {
                // The composer is the artist here, so the list's artist (often
                // the publisher) and date go with the copyright.
                std::string who = m3u.copyright.empty() && m3u.artist != d.author ? m3u.artist : m3u.copyright;
                std::string text = m3u.date.empty() || who.empty() ? m3u.date + who : m3u.date + " " + who;
                if (!text.empty()) d.copyright = text;
                add_note(d, "Ripped by", m3u.ripper);
            }
            gme_delete(emu);
            break;
        }
        case Family::Sid: {
            SidTune tune(path.c_str());
            if (!tune.getStatus()) break;
            const SidTuneInfo* info = tune.getInfo();
            if (info->numberOfInfoStrings() > 2) d.copyright = latin1(info->infoString(2));
            std::string text;
            for (unsigned i = 0; i < info->numberOfCommentStrings(); ++i) text += latin1(info->commentString(i), false) + "\n";
            add_note(d, "Comment", text);
            break;
        }
        case Family::Hvl: {
            hvl_tune* ht = hvl_open(path, g_opts.sample_rate);
            if (!ht) break;
            std::string names;
            for (int i = 1; i <= ht->ht_InstrumentNr; ++i) {
                ht->ht_Instruments[i].ins_Name[127] = 0;
                names += latin1(ht->ht_Instruments[i].ins_Name, false) + "\n";
            }
            add_note(d, "Instrument names", names);
            hvl_FreeTune(ht);
            break;
        }
        case Family::Ym: {
            YMMUSIC* m = ym_open(path, g_opts.sample_rate, err);
            if (!m) break;
            ymMusicInfo_t info;
            ymMusicGetInfo(m, &info);
            d.made_with = latin1(info.pSongPlayer);
            add_note(d, "Comment", latin1(info.pSongComment, false));
            ymMusicDestroy(m);
            break;
        }
        case Family::Mp3: {
            std::string title, artist, comment;
            read_id3(path, title, artist, &comment);
            add_note(d, "Comment", comment);
            break;
        }
        default: break;
    }
    err.clear();
    return true;
}

std::string note_name(double freq) {
    static const char* names[] = {"C-", "C#", "D-", "D#", "E-", "F-", "F#", "G-", "G#", "A-", "A#", "B-"};
    if (freq <= 0) return "---";
    int midi = static_cast<int>(std::lround(69 + 12 * std::log2(freq / 440.0)));
    if (midi < 0 || midi > 127) return "---";
    return std::string(names[midi % 12]) + std::to_string(midi / 12 - 1);
}

}  // namespace tp
