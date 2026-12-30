// Track lists that come with console rips. An HES, KSS or NSF file often can't
// say which of its track numbers hold music, so rips ship an .m3u that names
// them:
//
//   keita_hoshi-aldynes.hes::HES,$24,Stage 1,54,45,5
//   file::type,track,title,length,loop,fade,repeats
//
// This is the extended format of NEZplug and Game_Music_Emu, not the plain
// playlist kind of .m3u.
#pragma once

#include <string>
#include <vector>

namespace tp {

struct M3uTrack {
    int number = 0;
    bool decimal = false;  // decimal numbers usually count from 1, $hex from 0
    std::string title;
    double length = -1;    // seconds, one pass; -1 = not given
    double loop = -1;      // the part at the end of it that repeats
    double fade = -1;
    int repeats = -1;      // passes through the loop
};

struct M3u {
    std::string game, artist, composer, date, copyright, ripper;
    std::vector<M3uTrack> tracks;  // empty: no track list
    std::string signature;         // changes when the list does; "" without one
};

// Reads the lines about `file_name`. If none name it but the list is the
// file's own (`own`), every line counts: the music file was renamed.
M3u parse_m3u(const std::string& text, const std::string& file_name, bool own);

// The track list next to a file, in a folder or a zip: "name.m3u" if there is
// one, else the lines of any other .m3u there that name this file.
M3u find_m3u(const std::string& path);

}  // namespace tp
