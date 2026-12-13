// Playback engines for the Miyoo build: libopenmpt (tracker modules),
// Game_Music_Emu (console chip music) and libsidplayfp (C64 SID).
// Every engine renders interleaved stereo int16 at the rate it was opened with.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace tp {

enum class Family { None, Openmpt, Gme, Sid };

const char* family_name(Family f);

// Lower-case extension without the dot ("" when there is none).
std::string extension_of(const std::string& path);

// Which engine plays this file, from its extension.
Family family_of(const std::string& path);

// Quality settings worth comparing on a slow CPU. Index 0 is the default
// (what the Pi build uses); later entries are cheaper.
const std::vector<std::string>& variants_of(Family f);

class Track {
public:
    virtual ~Track() = default;
    // Fills `frames` stereo frames (2 * frames samples). Returns how many it
    // wrote; fewer than asked means the song ended.
    virtual int render(int16_t* out, int frames) = 0;
    virtual std::string title() const = 0;
    virtual int subsongs() const { return 1; }
};

// Opens `path` at `sample_rate` with variant number `variant`.
// Returns nullptr and sets `err` on failure.
std::unique_ptr<Track> open_track(const std::string& path, int sample_rate, int variant,
                                  std::string& err);

// Folder holding the C64 ROMs (kernal, basic, chargen) for RSID tunes; optional.
void set_sid_rom_dir(const std::string& dir);

}  // namespace tp
