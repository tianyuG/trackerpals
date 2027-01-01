// Playback engines: libopenmpt (tracker modules),
// Game_Music_Emu (console chip music) and libsidplayfp (C64 SID). A port of
// trackerpals/engines from the Pi build.
//
// A Song renders interleaved stereo int16 at the rate it was opened with. It is
// not thread safe: the player serialises calls with its own lock.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "m3u.h"

namespace tp {

enum class Family { None, Openmpt, Gme, Sid, Hvl, Ym, Mp3, Uade };

struct EngineOptions {
    int sample_rate = 48000;
    int mpt_taps = 8;        // libopenmpt interpolation: 8 sinc, 4 cubic, 2 linear, 1 none
    int sid_engine = 3;      // 0 reSIDfp, 1 reSIDfp fast, 2 reSID, 3 reSID fast (default)
    std::string rom_dir;     // C64 kernal/basic/chargen for RSID tunes; optional
    std::string songlengths; // HVSC Songlengths.md5; optional
    int loop_passes = 2;     // how often a marked loop plays in all, 1 to 6
    double default_seconds = 180;  // play time for tunes that never end on their own
    std::string uade_dir;    // UADE's players and its uadecore helper; empty: no UADE
};

struct SubsongInfo {
    int index = 0;
    std::string title;
    double duration = 0;  // seconds; 0 when the format can't tell
    int number = -1;  // the track number inside the file, when a track list renumbers them
};

struct Probe {
    std::string format;  // chip label, e.g. "MOD", "SID", "NSF"
    std::string title, author;
    int channels = 0;
    int default_subsong = 0;
    std::vector<SubsongInfo> subsongs;
};

struct PatternWindow {
    int pattern = -1;
    int current_row = 0;
    int first_row = 0;
    std::vector<std::vector<std::string>> rows;  // rows[r][channel]
};

class Song {
public:
    virtual ~Song() = default;
    // Fills up to `frames` stereo frames. Fewer means the song ended.
    virtual int render(int16_t* out, int frames) = 0;
    virtual double position() = 0;
    virtual void seek(double seconds) = 0;
    // Per-channel loudness 0..1; empty when unknown.
    virtual void channel_levels(std::vector<float>& out) { out.clear(); }
    virtual bool pattern_window(int before, int after, PatternWindow& out) { (void)before; (void)after; (void)out; return false; }
    // Current note per channel ("C-4", "---") for formats without patterns.
    virtual bool channel_notes(std::vector<std::string>& out) { (void)out; return false; }
    // The scrubber in Now Playing: step through the rows and change the speed.
    // Only formats with patterns that the engine can jump around in.
    virtual bool can_scrub() const { return false; }
    // again: go on from the row the last step went to, not from where playing has got since.
    virtual bool step_rows(int delta, bool again) { (void)delta; (void)again; return false; }
    virtual void set_tempo_factor(double factor) { (void)factor; }
    virtual double tempo_bpm() { return 0; }  // 0 = unknown
    // Plays the looped part this often in all from now on, for this tune only.
    virtual bool set_loop_plays(int passes) { (void)passes; return false; }
    virtual bool loop_adjustable() const { return false; }
    // The instrument named by a pattern cell's instrument field ("01"), or "".
    virtual std::string instrument_name(const std::string& cell) const { (void)cell; return ""; }

    std::string format, title, author;
    std::string format_name;  // the format's full name, for the Info screen, when the chip text isn't it
    int subsong = 0;
    int subsong_count = 1;
    double duration = 0;  // everything that will play, repeats and fade included
    // Where the music goes back to when it loops, and where it jumps from, in
    // seconds. -1 when the format or file doesn't say; a start of 0 means the
    // whole tune repeats.
    double loop_start = -1, loop_end = -1;
    int loop_plays = 1;  // how often that part plays in all
protected:
    void change_passes(int passes) {
        duration += (passes - loop_plays) * (loop_end - loop_start);
        loop_plays = passes;
    }
public:
    std::vector<std::string> channel_names;
};

void engines_init(const EngineOptions& opts);
const EngineOptions& engine_options();

std::string extension_of(const std::string& path);
std::string basename_of(const std::string& path);
std::string stem_of(const std::string& path);
Family family_of(const std::string& path);
inline bool is_playable(const std::string& path) { return family_of(path) != Family::None; }
// Format chip text from the extension (or Amiga-style prefix).
std::string label_for(const std::string& path);

// subsong < 0 picks the file's default subsong.
// `m3u` is the track list that came with a console rip, from find_m3u().
std::unique_ptr<Song> open_song(const std::string& path, int subsong, std::string& err, const M3u& m3u = M3u());
bool probe(const std::string& path, Probe& out, std::string& err, const M3u& m3u = M3u());

// What the Info screen shows about a file, beyond what the database holds.
struct NoteSection {
    std::string heading;             // "Song message", "Sample names", ...
    std::vector<std::string> lines;  // UTF-8, as the artist laid them out
};

struct Details {
    std::string title, author, format;
    std::string made_with, saved, copyright, system;  // empty when unknown
    int subsong = 0, subsong_count = 1, channels = 0;
    double duration = 0, loop_start = -1, loop_end = -1;
    Family family = Family::None;
    std::vector<NoteSection> notes;
};
bool read_details(const std::string& path, int subsong, Details& out, std::string& err, const M3u& m3u = M3u());

std::string note_name(double freq_hz);

// UADE runs each Amiga tune in a helper program. The player keeps one running
// while UADE tunes play: prepare() starts one in the background before such a
// tune comes up, release() stops the spare when none is coming.
void uade_prepare();
void uade_release();

}  // namespace tp
