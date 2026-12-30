#include "m3u.h"

#include <strings.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <mutex>

#include "engines.h"
#include "library.h"
#include "player.h"
#include "vfs.h"

namespace tp {

namespace {

const long kMaxM3uSize = 256 * 1024;

std::string trimmed(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    return s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1);
}

bool valid_utf8(const std::string& s) {
    for (size_t i = 0; i < s.size();) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        int more = c < 0x80 ? 0 : c >= 0xC2 && c < 0xE0 ? 1 : c >= 0xE0 && c < 0xF0 ? 2 : c >= 0xF0 && c < 0xF5 ? 3 : -1;
        if (more < 0 || i + static_cast<size_t>(more) >= s.size() + (more == 0)) return false;
        for (int k = 1; k <= more; ++k)
            if ((static_cast<unsigned char>(s[i + static_cast<size_t>(k)]) & 0xC0) != 0x80) return false;
        i += static_cast<size_t>(more) + 1;
    }
    return true;
}

std::string to_utf8(const std::string& s) {
    if (valid_utf8(s)) return s;
    std::string out;
    for (unsigned char c : s) {
        if (c < 0x80) {
            out += static_cast<char>(c);
        } else {
            out += static_cast<char>(0xC0 | (c >> 6));
            out += static_cast<char>(0x80 | (c & 0x3F));
        }
    }
    return out;
}

// "1:05.5" in seconds, -1 if there is no number.
double parse_time(const std::string& field) {
    double total = 0, part = 0, scale = 0;
    bool any = false;
    for (char c : trimmed(field)) {
        if (isdigit(static_cast<unsigned char>(c))) {
            any = true;
            if (scale > 0) {
                part += (c - '0') * scale;
                scale /= 10;
            } else {
                part = part * 10 + (c - '0');
            }
        } else if (c == ':') {
            total = (total + part) * 60;
            part = 0;
        } else if (c == '.') {
            scale = 0.1;
        } else {
            break;
        }
    }
    return any ? total + part : -1;
}

// Reads up to an unescaped comma (or the end) that `stop` accepts, given the
// text after it. Leaves `pos` after the comma.
template <class Stop>
std::string take_field(const std::string& s, size_t& pos, Stop stop) {
    std::string out;
    while (pos < s.size()) {
        char c = s[pos++];
        if (c == ',' && stop(s, pos)) break;
        if (c == '\\' && pos < s.size()) c = s[pos++];
        out += c;
    }
    return trimmed(out);
}

bool any_comma(const std::string&, size_t) { return true; }

char after_spaces(const std::string& s, size_t pos) {
    while (pos < s.size() && s[pos] == ' ') ++pos;
    return pos < s.size() ? s[pos] : '\0';
}

bool parse_line(const std::string& line, std::string& file, M3uTrack& t) {
    size_t pos = 0, type = line.find("::");
    if (type != std::string::npos) {
        file = trimmed(line.substr(0, type));
        pos = line.find(',', type);
        if (pos == std::string::npos) return false;
        ++pos;
    } else {
        file = take_field(line, pos, [](const std::string& s, size_t p) {
            char c = after_spaces(s, p);
            return c == '$' || isdigit(static_cast<unsigned char>(c));
        });
        if (pos >= line.size()) return false;  // a plain playlist line: no track number
    }
    // Backslashes in file names are Windows folders or escapes; the last part is enough.
    std::replace(file.begin(), file.end(), '\\', '/');
    file = file.substr(file.find_last_of('/') + 1);

    std::string number = take_field(line, pos, any_comma);
    if (number.empty()) return false;
    t.decimal = number[0] != '$';
    const char* digits = number.c_str() + (t.decimal ? 0 : 1);
    char* end = nullptr;
    long n = strtol(digits, &end, t.decimal ? 10 : 16);
    if (end == digits || n < 0 || n > 0xFFFF) return false;
    t.number = static_cast<int>(n);
    t.title = to_utf8(take_field(line, pos, [](const std::string& s, size_t p) {
        char c = after_spaces(s, p);
        return c == ',' || c == '-' || c == '\0' || isdigit(static_cast<unsigned char>(c));
    }));
    t.length = parse_time(take_field(line, pos, any_comma));
    std::string loop = take_field(line, pos, any_comma);
    if (t.length > 0) {
        if (loop == "-") t.loop = t.length;                                    // all of it
        else if (!loop.empty() && loop.back() == '-') t.loop = t.length - parse_time(loop);  // "9-": from 9 s on
        else t.loop = parse_time(loop);                                        // "45": the last 45 s
        if (t.loop <= 0 || t.loop > t.length) t.loop = -1;
    }
    t.fade = parse_time(take_field(line, pos, any_comma));
    std::string repeats = take_field(line, pos, any_comma);
    if (!repeats.empty()) t.repeats = atoi(repeats.c_str());
    return true;
}

// "# @COMPOSER  Keita Hoshi" or "# Composer: Keita Hoshi".
void parse_comment(const std::string& line, M3u& m) {
    std::string s = trimmed(line.substr(1));
    std::string key, value;
    size_t split;
    if (!s.empty() && s[0] == '@') {
        split = s.find_first_of(" \t");
        if (split == std::string::npos) return;
        key = s.substr(1, split - 1);
    } else {
        split = s.find(':');
        if (split == std::string::npos) return;
        key = trimmed(s.substr(0, split));
    }
    value = to_utf8(trimmed(s.substr(split + 1)));
    struct { const char* name; std::string M3u::*field; } keys[] = {
        {"title", &M3u::game}, {"game", &M3u::game}, {"artist", &M3u::artist}, {"composer", &M3u::composer},
        {"date", &M3u::date}, {"copyright", &M3u::copyright}, {"ripper", &M3u::ripper}, {"ripping", &M3u::ripper}};
    for (auto& k : keys)
        if (strcasecmp(key.c_str(), k.name) == 0 && (m.*k.field).empty()) m.*k.field = value;
}

struct FolderLists {
    std::string folder;
    double read_at = -1e9;
    std::vector<std::pair<std::string, std::string>> lists;  // name, text
};

// The .m3u files of the folder last asked about, kept for a few seconds so
// that indexing a folder reads them once.
const FolderLists& folder_lists(const std::string& folder) {
    static FolderLists last;
    double now = monotonic_seconds();
    if (last.folder == folder && now - last.read_at < 5) return last;
    last.folder = folder;
    last.lists.clear();
    for (auto& e : vfs_list(folder)) {
        if (e.dir || e.size > kMaxM3uSize || extension_of(e.name) != "m3u") continue;
        std::string local = vfs_local(folder + "/" + e.name);
        std::ifstream f(local, std::ios::binary);
        if (local.empty() || !f) continue;
        last.lists.push_back({e.name, std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>())});
    }
    std::sort(last.lists.begin(), last.lists.end(),
              [](const auto& a, const auto& b) { return natural_less(a.first, b.first); });
    last.read_at = monotonic_seconds();
    return last;
}

void sign(M3u& m) {
    if (m.tracks.empty()) return;
    unsigned long long h = 1469598103934665603ULL;
    auto add = [&h](const std::string& s) {
        for (unsigned char c : s + "\n") h = (h ^ c) * 1099511628211ULL;
    };
    for (auto* s : {&m.game, &m.artist, &m.composer, &m.date, &m.copyright, &m.ripper}) add(*s);
    char buf[128];
    for (auto& t : m.tracks) {
        add(t.title);
        snprintf(buf, sizeof buf, "%d %d %.2f %.2f %.2f %d", t.number, t.decimal, t.length, t.loop, t.fade, t.repeats);
        add(buf);
    }
    snprintf(buf, sizeof buf, "%016llx", h);
    m.signature = buf;
}

}  // namespace

M3u parse_m3u(const std::string& text, const std::string& file_name, bool own) {
    M3u m;
    std::vector<M3uTrack> all;
    size_t pos = text.compare(0, 3, "\xEF\xBB\xBF") == 0 ? 3 : 0;
    while (pos < text.size()) {
        size_t end = text.find_first_of("\r\n", pos);
        if (end == std::string::npos) end = text.size();
        std::string line = trimmed(text.substr(pos, end - pos));
        pos = end + 1;
        if (line.empty()) continue;
        if (line[0] == '#') {
            parse_comment(line, m);
            continue;
        }
        std::string file;
        M3uTrack t;
        if (!parse_line(line, file, t)) continue;
        all.push_back(t);
        if (strcasecmp(to_utf8(file).c_str(), to_utf8(file_name).c_str()) == 0) m.tracks.push_back(t);
    }
    if (m.tracks.empty() && own) m.tracks = std::move(all);
    sign(m);
    return m;
}

M3u find_m3u(const std::string& path) {
    if (family_of(path) != Family::Gme) return M3u();
    static std::mutex mu;
    std::lock_guard<std::mutex> lock(mu);
    size_t slash = path.find_last_of('/');
    if (slash == std::string::npos) return M3u();
    std::string name = path.substr(slash + 1);
    const FolderLists& dir = folder_lists(path.substr(0, slash));
    for (auto& l : dir.lists) {
        std::string stem = l.first.substr(0, l.first.size() - 4);
        if (strcasecmp(stem.c_str(), name.c_str()) != 0 && strcasecmp(stem.c_str(), stem_of(name).c_str()) != 0) continue;
        M3u m = parse_m3u(l.second, name, true);
        if (!m.tracks.empty()) return m;
    }
    // One .m3u for each track is common too.
    M3u joined;
    for (auto& l : dir.lists) {
        M3u m = parse_m3u(l.second, name, false);
        if (m.tracks.empty()) continue;
        if (joined.tracks.empty()) joined = m;
        else joined.tracks.insert(joined.tracks.end(), m.tracks.begin(), m.tracks.end());
    }
    sign(joined);
    return joined;
}

}  // namespace tp
