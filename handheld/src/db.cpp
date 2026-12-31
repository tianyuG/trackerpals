#include "db.h"

#include <sqlite3.h>
#include <sys/stat.h>
#include <sys/time.h>

#include <algorithm>

#include "engines.h"
#include "library.h"
#include "vfs.h"

namespace tp {

namespace {

const char* kSchema = R"SQL(
CREATE TABLE IF NOT EXISTS roots (
    id INTEGER PRIMARY KEY,
    path TEXT NOT NULL UNIQUE,
    label TEXT
);
CREATE TABLE IF NOT EXISTS tracks (
    id INTEGER PRIMARY KEY,
    content_hash TEXT NOT NULL UNIQUE,
    format TEXT,
    title TEXT,
    author TEXT,
    channels INTEGER,
    subsong_count INTEGER NOT NULL DEFAULT 1,
    default_subsong INTEGER NOT NULL DEFAULT 0
);
CREATE TABLE IF NOT EXISTS locations (
    id INTEGER PRIMARY KEY,
    track_id INTEGER NOT NULL REFERENCES tracks(id) ON DELETE CASCADE,
    root_id INTEGER REFERENCES roots(id),
    path TEXT NOT NULL UNIQUE,
    dir TEXT NOT NULL,
    size INTEGER,
    mtime REAL,
    last_seen REAL
);
CREATE INDEX IF NOT EXISTS locations_dir ON locations(dir);
CREATE INDEX IF NOT EXISTS locations_track ON locations(track_id);
CREATE TABLE IF NOT EXISTS subsongs (
    id INTEGER PRIMARY KEY,
    track_id INTEGER NOT NULL REFERENCES tracks(id) ON DELETE CASCADE,
    subsong INTEGER NOT NULL,
    title TEXT,
    duration_ms INTEGER,
    rating INTEGER CHECK (rating IS NULL OR rating BETWEEN 1 AND 5),
    UNIQUE (track_id, subsong)
);
CREATE TABLE IF NOT EXISTS plays (
    id INTEGER PRIMARY KEY,
    subsong_id INTEGER NOT NULL REFERENCES subsongs(id) ON DELETE CASCADE,
    played_at REAL NOT NULL
);
CREATE INDEX IF NOT EXISTS plays_subsong ON plays(subsong_id, played_at);
CREATE TRIGGER IF NOT EXISTS plays_keep_last_10 AFTER INSERT ON plays BEGIN
    DELETE FROM plays WHERE subsong_id = NEW.subsong_id AND id NOT IN (
        SELECT id FROM plays WHERE subsong_id = NEW.subsong_id
        ORDER BY played_at DESC, id DESC LIMIT 10);
END;
CREATE TABLE IF NOT EXISTS playlists (
    id INTEGER PRIMARY KEY,
    name TEXT NOT NULL,
    created_at REAL NOT NULL
);
CREATE TABLE IF NOT EXISTS playlist_items (
    id INTEGER PRIMARY KEY,
    playlist_id INTEGER NOT NULL REFERENCES playlists(id) ON DELETE CASCADE,
    subsong_id INTEGER NOT NULL REFERENCES subsongs(id) ON DELETE CASCADE,
    position INTEGER NOT NULL
);
CREATE TABLE IF NOT EXISTS queue (
    position INTEGER PRIMARY KEY,
    subsong_id INTEGER NOT NULL REFERENCES subsongs(id) ON DELETE CASCADE
);
CREATE TABLE IF NOT EXISTS shuffle_played (
    scope TEXT NOT NULL,
    path TEXT NOT NULL,
    subsong INTEGER NOT NULL,
    PRIMARY KEY (scope, path, subsong)
);
CREATE TABLE IF NOT EXISTS settings (
    key TEXT PRIMARY KEY,
    value TEXT
);
)SQL";

std::string dir_of(const std::string& path) {
    size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? "" : path.substr(0, slash);
}

std::string like_prefix(const std::string& prefix) {
    std::string out;
    for (char c : prefix) {
        if (c == '\\' || c == '%' || c == '_') out += '\\';
        out += c;
    }
    return out + "%";
}

bool exists(const std::string& path) { return vfs_exists(path); }

// Columns added after the Pi build's schema. Older databases get them here.
void add_column(sqlite3* db, const std::string& table, const std::string& column, const std::string& type) {
    bool found = false;
    sqlite3_stmt* s = nullptr;
    sqlite3_prepare_v2(db, ("PRAGMA table_info(" + table + ")").c_str(), -1, &s, nullptr);
    while (s && sqlite3_step(s) == SQLITE_ROW) {
        const unsigned char* name = sqlite3_column_text(s, 1);
        if (name && column == reinterpret_cast<const char*>(name)) found = true;
    }
    sqlite3_finalize(s);
    if (!found)
        sqlite3_exec(db, ("ALTER TABLE " + table + " ADD COLUMN " + column + " " + type).c_str(), nullptr, nullptr, nullptr);
}

void migrate(sqlite3* db) {
    add_column(db, "locations", "missing", "INTEGER NOT NULL DEFAULT 0");
    // Stays NULL for tracks indexed before this column existed.
    add_column(db, "tracks", "added_at", "REAL");
    add_column(db, "tracks", "hidden", "INTEGER NOT NULL DEFAULT 0");
    // The .m3u track list a file was indexed with, and the track number inside
    // the file when that list renumbers them (NULL = the same as subsong).
    add_column(db, "locations", "track_list", "TEXT");
    add_column(db, "subsongs", "number", "INTEGER");
    add_column(db, "queue", "grp", "INTEGER NOT NULL DEFAULT 0");
    add_column(db, "queue", "folder", "TEXT");
    for (const char* table : {"queue", "playlist_items"}) {
        add_column(db, table, "off", "INTEGER NOT NULL DEFAULT 0");
        add_column(db, table, "ord", "INTEGER NOT NULL DEFAULT 0");
        add_column(db, table, "sort", "INTEGER NOT NULL DEFAULT 0");
    }
    add_column(db, "playlist_items", "grp", "INTEGER NOT NULL DEFAULT 0");
    add_column(db, "playlist_items", "folder", "TEXT");
}

}  // namespace

double now_seconds() {
    timeval tv;
    gettimeofday(&tv, nullptr);
    return tv.tv_sec + tv.tv_usec * 1e-6;
}

// A prepared statement that finalizes itself. Bind with 1-based indexes.
class Database::Stmt {
public:
    Stmt(sqlite3* db, const char* sql) { sqlite3_prepare_v2(db, sql, -1, &s_, nullptr); }
    ~Stmt() { sqlite3_finalize(s_); }
    Stmt& bind(int i, long v) { sqlite3_bind_int64(s_, i, v); return *this; }
    Stmt& bind(int i, int v) { sqlite3_bind_int64(s_, i, v); return *this; }
    Stmt& bind(int i, double v) { sqlite3_bind_double(s_, i, v); return *this; }
    Stmt& bind(int i, const std::string& v) { sqlite3_bind_text(s_, i, v.c_str(), -1, SQLITE_TRANSIENT); return *this; }
    Stmt& bind_null(int i) { sqlite3_bind_null(s_, i); return *this; }
    bool step() { return s_ && sqlite3_step(s_) == SQLITE_ROW; }
    void run() { if (s_) sqlite3_step(s_); }
    void reset() { sqlite3_reset(s_); sqlite3_clear_bindings(s_); }
    long i64(int c) { return static_cast<long>(sqlite3_column_int64(s_, c)); }
    double dbl(int c) { return sqlite3_column_double(s_, c); }
    bool null(int c) { return sqlite3_column_type(s_, c) == SQLITE_NULL; }
    std::string text(int c) {
        const unsigned char* t = sqlite3_column_text(s_, c);
        return t ? reinterpret_cast<const char*>(t) : "";
    }

private:
    sqlite3_stmt* s_ = nullptr;
};

// Columns: subsong_id, grp, folder, off, ord, sort.
QueueItem Database::read_item(Stmt& s) {
    QueueItem q;
    q.id = s.i64(0);
    q.group = s.i64(1);
    q.folder = s.text(2);
    q.off = s.i64(3) != 0;
    q.order = static_cast<int>(s.i64(4));
    q.sort = static_cast<int>(s.i64(5));
    return q;
}

void Database::bind_item(Stmt& s, int first, const QueueItem& q) {
    s.bind(first, q.id).bind(first + 1, q.group);
    if (q.group) s.bind(first + 2, q.folder); else s.bind_null(first + 2);
    s.bind(first + 3, static_cast<long>(q.off)).bind(first + 4, static_cast<long>(q.order)).bind(first + 5, static_cast<long>(q.sort));
}

const char* block_sort_label(int sort) {
    static const char* names[] = {"Custom", "A-Z", "Z-A", "[A-Z]", "[Z-A]"};
    return sort >= 0 && sort < 5 ? names[sort] : names[0];
}


Database::Database(const std::string& path) {
    if (sqlite3_open(path.c_str(), &db_) != SQLITE_OK) {
        error_ = db_ ? sqlite3_errmsg(db_) : "cannot open database";
        sqlite3_close(db_);
        db_ = nullptr;
        return;
    }
    sqlite3_busy_timeout(db_, 5000);
    exec("PRAGMA foreign_keys = ON");
    // The SD card is FAT32: a rollback journal is the safe choice there.
    exec("PRAGMA journal_mode = TRUNCATE");
    exec("PRAGMA synchronous = NORMAL");
    exec(kSchema);
    migrate(db_);
}

Database::~Database() { sqlite3_close(db_); }

void Database::exec(const char* sql) {
    char* msg = nullptr;
    if (sqlite3_exec(db_, sql, nullptr, nullptr, &msg) != SQLITE_OK && msg) {
        error_ = msg;
        sqlite3_free(msg);
    }
}

// ---- library -----------------------------------------------------------

bool Database::location(const std::string& path, Location& out) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    Stmt s(db_, "SELECT track_id, size, mtime, track_list FROM locations WHERE path = ?");
    s.bind(1, path);
    if (!s.step()) return false;
    out.track_id = s.i64(0);
    out.size = s.i64(1);
    out.mtime = s.dbl(2);
    out.track_list = s.text(3);
    return true;
}

void Database::touch_location(const std::string& path) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    Stmt s(db_, "UPDATE locations SET last_seen = ?, missing = 0 WHERE path = ?");
    s.bind(1, now_seconds()).bind(2, path).run();
}

long Database::upsert_file(const std::string& path, const std::string& root, long size, double mtime,
                           const std::string& content_hash, const Probe& probe, const std::string& track_list) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    exec("BEGIN");
    long track_id = 0;
    bool restore = false;
    int count = std::max<int>(1, static_cast<int>(probe.subsongs.size()));
    {
        Stmt s(db_, "SELECT id FROM tracks WHERE content_hash = ?");
        s.bind(1, content_hash);
        if (s.step()) track_id = s.i64(0);
    }
    if (track_id) {
        Stmt s(db_, "UPDATE tracks SET format=?, title=?, author=?, channels=?, subsong_count=?, default_subsong=? WHERE id=?");
        s.bind(1, probe.format).bind(2, probe.title).bind(3, probe.author).bind(4, probe.channels)
            .bind(5, count).bind(6, probe.default_subsong).bind(7, track_id).run();
    } else {
        Stmt s(db_, "INSERT INTO tracks(content_hash, format, title, author, channels, subsong_count, default_subsong, added_at) VALUES (?,?,?,?,?,?,?,?)");
        s.bind(1, content_hash).bind(2, probe.format).bind(3, probe.title).bind(4, probe.author)
            .bind(5, probe.channels).bind(6, count).bind(7, probe.default_subsong).bind(8, now_seconds()).run();
        track_id = static_cast<long>(sqlite3_last_insert_rowid(db_));
        restore = true;
    }
    store_subsongs(track_id, probe);
    long root_id = 0;
    if (!root.empty()) {
        Stmt s(db_, "SELECT id FROM roots WHERE path = ?");
        s.bind(1, root);
        if (s.step()) {
            root_id = s.i64(0);
        } else {
            Stmt i(db_, "INSERT INTO roots(path, label) VALUES (?, ?)");
            i.bind(1, root).bind(2, basename_of(root)).run();
            root_id = static_cast<long>(sqlite3_last_insert_rowid(db_));
        }
    }
    {
        Stmt s(db_, "INSERT INTO locations(track_id, root_id, path, dir, size, mtime, last_seen, track_list) VALUES (?,?,?,?,?,?,?,?) "
                    "ON CONFLICT(path) DO UPDATE SET track_id=excluded.track_id, root_id=excluded.root_id, "
                    "size=excluded.size, mtime=excluded.mtime, last_seen=excluded.last_seen, track_list=excluded.track_list, missing=0");
        s.bind(1, track_id);
        if (root_id) s.bind(2, root_id);
        else s.bind_null(2);
        s.bind(3, path).bind(4, dir_of(path)).bind(5, size).bind(6, mtime).bind(7, now_seconds()).bind(8, track_list).run();
    }
    if (restore) restore_from_archive(content_hash, track_id);
    exec("COMMIT");
    return track_id;
}

// Writes the track's list of subsongs. When an .m3u appears, changes or goes
// away, the same tune can get another place in the list; ratings and history
// follow the track number inside the file. Rows that are no longer listed but
// hold something of the user's stay, hidden, with a negative place.
void Database::store_subsongs(long track_id, const Probe& probe) {
    std::vector<SubsongInfo> list = probe.subsongs;
    if (list.empty()) list.push_back(SubsongInfo());
    std::map<int, std::vector<long>> old;  // number -> rows
    bool same = true;
    long lowest = 0;
    {
        Stmt s(db_, "SELECT id, subsong, COALESCE(number, subsong) FROM subsongs WHERE track_id = ? ORDER BY subsong < 0, subsong");
        s.bind(1, track_id);
        while (s.step()) {
            long place = s.i64(1);
            int number = static_cast<int>(s.i64(2));
            old[number].push_back(s.i64(0));
            lowest = std::min(lowest, place);
            if (place < 0) continue;
            if (place >= static_cast<long>(list.size())) same = false;
            else if (number != (list[place].number < 0 ? list[place].index : list[place].number)) same = false;
        }
    }
    if (!same) {
        // Below every place in use, so no two rows collide on the way.
        Stmt s(db_, "UPDATE subsongs SET number = COALESCE(number, subsong), subsong = ? - id WHERE track_id = ?");
        s.bind(1, lowest - 1).bind(2, track_id).run();
    }
    Stmt move(db_, "UPDATE subsongs SET subsong = ?, number = ?, title = ?, duration_ms = ? WHERE id = ?");
    Stmt add(db_, "INSERT INTO subsongs(subsong, number, title, duration_ms, track_id) VALUES (?,?,?,?,?)");
    for (auto& sub : list) {
        auto& rows = old[sub.number < 0 ? sub.index : sub.number];
        Stmt& s = rows.empty() ? add : move;
        s.bind(1, sub.index).bind(3, sub.title);
        if (sub.number < 0) s.bind_null(2); else s.bind(2, sub.number);
        if (sub.duration > 0) s.bind(4, static_cast<long>(sub.duration * 1000)); else s.bind_null(4);
        s.bind(5, rows.empty() ? track_id : rows.front()).run();
        s.reset();
        if (!rows.empty()) rows.erase(rows.begin());
    }
    if (!same) {
        Stmt s(db_, "DELETE FROM subsongs WHERE track_id = ? AND subsong < 0 AND rating IS NULL "
                    "AND id NOT IN (SELECT subsong_id FROM plays) AND id NOT IN (SELECT subsong_id FROM playlist_items) "
                    "AND id NOT IN (SELECT subsong_id FROM queue)");
        s.bind(1, track_id).run();
    }
}

void Database::remove_location(const std::string& path) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    Stmt s(db_, "DELETE FROM locations WHERE path = ?");
    s.bind(1, path).run();
}

void Database::mark_missing(const std::vector<std::string>& paths) {
    if (paths.empty()) return;
    std::lock_guard<std::recursive_mutex> lock(mu_);
    exec("BEGIN");
    Stmt s(db_, "UPDATE locations SET missing = 1 WHERE path = ?");
    for (auto& p : paths) {
        s.bind(1, p).run();
        s.reset();
    }
    exec("COMMIT");
}

std::vector<std::string> Database::locations_under(const std::string& folder) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    std::string f = folder;
    while (f.size() > 1 && f.back() == '/') f.pop_back();
    Stmt s(db_, "SELECT path FROM locations WHERE dir = ? OR dir LIKE ? ESCAPE '\\'");
    s.bind(1, f).bind(2, like_prefix(f + "/"));
    std::vector<std::string> out;
    while (s.step()) out.push_back(s.text(0));
    return out;
}

FolderSummary Database::folder_summary(const std::string& folder) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    std::string f = folder;
    while (f.size() > 1 && f.back() == '/') f.pop_back();
    FolderSummary out;
    Stmt s(db_,
           "SELECT l.dir, l.path, COALESCE(t.format, ''), "
           "(SELECT COUNT(*) FROM subsongs s WHERE s.track_id = t.id), "
           "(SELECT COUNT(*) FROM subsongs s WHERE s.track_id = t.id AND s.duration_ms > 0), "
           "(SELECT COALESCE(SUM(s.duration_ms), 0) FROM subsongs s WHERE s.track_id = t.id AND s.duration_ms > 0), "
           "COALESCE(t.hidden, 0) FROM locations l JOIN tracks t ON t.id = l.track_id WHERE l.dir = ? OR l.dir LIKE ? ESCAPE '\\'");
    s.bind(1, f).bind(2, like_prefix(f + "/"));
    std::set<std::string> dirs, direct;
    std::map<std::string, long> formats;
    while (s.step()) {
        std::string dir = s.text(0);
        ++out.files;
        out.hidden += s.i64(6) != 0;
        std::string format = s.text(2);
        ++formats[format.empty() ? "Other" : format];
        out.tunes += std::max<long>(1, s.i64(3));
        out.timed += s.i64(4);
        out.seconds += s.i64(5) / 1000.0;
        if (dir != f) {
            dirs.insert(dir);
            std::string rest = dir.substr(f.size() + 1);
            direct.insert(rest.substr(0, rest.find('/')));
            // Folders on the way down count too, even with no tunes of their own.
            for (size_t p = rest.find('/'); p != std::string::npos; p = rest.find('/', p + 1)) dirs.insert(f + "/" + rest.substr(0, p));
        }
    }
    out.subfolders = static_cast<long>(dirs.size());
    out.direct_subfolders = static_cast<long>(direct.size());
    out.formats.assign(formats.begin(), formats.end());
    std::sort(out.formats.begin(), out.formats.end(), [](const auto& a, const auto& b) {
        return a.second != b.second ? a.second > b.second : a.first < b.first;
    });
    return out;
}

std::vector<SubsongRow> Database::subsong_rows(const std::string& where, const std::vector<std::string>& args) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    std::string sql =
        "SELECT s.id, s.track_id, s.subsong, s.title, s.duration_ms, s.rating, "
        "(SELECT MAX(played_at) FROM plays p WHERE p.subsong_id = s.id) FROM subsongs s " + where + " ORDER BY s.subsong";
    Stmt s(db_, sql.c_str());
    for (size_t i = 0; i < args.size(); ++i) s.bind(static_cast<int>(i + 1), args[i]);
    std::vector<SubsongRow> out;
    while (s.step()) {
        SubsongRow r;
        r.id = s.i64(0);
        r.track_id = s.i64(1);
        r.subsong = static_cast<int>(s.i64(2));
        r.title = s.text(3);
        r.duration = s.null(4) ? 0 : s.i64(4) / 1000.0;
        r.rating = s.null(5) ? 0 : static_cast<int>(s.i64(5));
        r.last_played = s.null(6) ? 0 : s.dbl(6);
        out.push_back(r);
    }
    return out;
}

std::vector<SubsongRow> Database::subsongs_for_path(const std::string& path) {
    return subsong_rows("JOIN locations l ON l.track_id = s.track_id WHERE l.path = ? AND s.subsong >= 0", {path});
}

bool Database::subsong(long subsong_id, SubsongRow& out) {
    auto rows = subsong_rows("WHERE s.id = ?", {std::to_string(subsong_id)});
    if (rows.empty()) return false;
    out = rows[0];
    return true;
}

long Database::subsong_id(const std::string& path, int subsong) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    Stmt s(db_, "SELECT s.id FROM subsongs s JOIN locations l ON l.track_id = s.track_id WHERE l.path = ? AND s.subsong = ?");
    s.bind(1, path).bind(2, subsong);
    return s.step() ? s.i64(0) : 0;
}

int Database::default_subsong(long track_id) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    Stmt s(db_, "SELECT default_subsong FROM tracks WHERE id = ?");
    s.bind(1, track_id);
    return s.step() ? static_cast<int>(s.i64(0)) : 0;
}

bool Database::resolve(long subsong_id, std::string& path, int& subsong) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    Stmt s(db_, "SELECT l.path, s.subsong FROM subsongs s JOIN locations l ON l.track_id = s.track_id "
                "WHERE s.id = ? AND s.subsong >= 0 ORDER BY l.missing, l.last_seen DESC");
    s.bind(1, subsong_id);
    while (s.step()) {
        std::string p = s.text(0);
        if (exists(p)) {
            path = p;
            subsong = static_cast<int>(s.i64(1));
            return true;
        }
    }
    return false;
}

bool Database::describe(long subsong_id, Described& out) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    Stmt s(db_, "SELECT s.subsong, s.title, s.rating, s.duration_ms, t.title, t.format, t.subsong_count, t.hidden "
                "FROM subsongs s JOIN tracks t ON t.id = s.track_id WHERE s.id = ?");
    s.bind(1, subsong_id);
    if (!s.step()) return false;
    out = Described();
    out.subsong = static_cast<int>(s.i64(0));
    std::string sub_title = s.text(1);
    out.rating = s.null(2) ? 0 : static_cast<int>(s.i64(2));
    out.duration = s.null(3) ? 0 : s.i64(3) / 1000.0;
    std::string title = s.text(4);
    out.format = s.text(5);
    int count = static_cast<int>(s.i64(6));
    out.hidden = s.i64(7) != 0;
    std::string path;
    int sub;
    if (resolve(subsong_id, path, sub)) {
        out.path = path;
        out.file = basename_of(path);
    } else {
        Stmt l(db_, "SELECT l.path FROM locations l JOIN subsongs s ON s.track_id = l.track_id WHERE s.id = ? LIMIT 1");
        l.bind(1, subsong_id);
        out.file = l.step() ? basename_of(l.text(0)) : "(missing)";
    }
    if (title.empty()) title = out.file == "(missing)" ? out.file : stem_of(out.file);
    if (count > 1) {
        if (out.subsong >= 0) title += " #" + std::to_string(out.subsong + 1);
        if (!sub_title.empty()) title += " " + sub_title;
    }
    out.title = title;
    return true;
}

bool Database::file_facts(const std::string& path, FileFacts& out) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    Stmt s(db_, "SELECT l.size, l.mtime, t.added_at FROM locations l JOIN tracks t ON t.id = l.track_id WHERE l.path = ?");
    s.bind(1, path);
    if (!s.step()) return false;
    out.size = s.i64(0);
    out.mtime = s.dbl(1);
    out.added_at = s.null(2) ? 0 : s.dbl(2);
    return true;
}

std::map<std::string, FileStats> Database::folder_stats(const std::string& folder) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    Stmt s(db_, "SELECT l.path, MAX(p.played_at), MAX(s.rating), t.subsong_count, "
                "t.subsong_count = 256 AND t.format IN ('HES', 'KSS') AND COALESCE(l.track_list, '') = '', t.hidden FROM locations l "
                "JOIN tracks t ON t.id = l.track_id JOIN subsongs s ON s.track_id = l.track_id AND s.subsong >= 0 "
                "LEFT JOIN plays p ON p.subsong_id = s.id WHERE l.dir = ? GROUP BY l.path");
    s.bind(1, folder);
    std::map<std::string, FileStats> out;
    while (s.step()) {
        FileStats f;
        f.last_played = s.null(1) ? 0 : s.dbl(1);
        f.rating = s.null(2) ? 0 : static_cast<int>(s.i64(2));
        f.subsong_count = std::max(1, static_cast<int>(s.i64(3)));
        f.guessed = s.i64(4) != 0;
        f.hidden = s.i64(5) != 0;
        out[s.text(0)] = f;
    }
    return out;
}

// ---- missing files and the archive --------------------------------------
//
// The archive is a second database with the same tables, attached as
// "archive". Compacting moves tracks with no file on the card into it, with
// their ratings, history and last known paths; indexing a file whose content
// is in the archive brings them back.

bool Database::attach_archive(const std::string& path) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    if (archive_attached_) return true;
    {
        // Create its tables with a connection of its own.
        sqlite3* a = nullptr;
        if (sqlite3_open(path.c_str(), &a) != SQLITE_OK) {
            sqlite3_close(a);
            return false;
        }
        sqlite3_exec(a, "PRAGMA journal_mode = TRUNCATE", nullptr, nullptr, nullptr);
        sqlite3_exec(a, kSchema, nullptr, nullptr, nullptr);
        migrate(a);
        sqlite3_close(a);
    }
    Stmt s(db_, "ATTACH DATABASE ? AS archive");
    s.bind(1, path);
    s.run();
    Stmt check(db_, "SELECT COUNT(*) FROM archive.tracks");
    archive_attached_ = check.step();
    return archive_attached_;
}

LibraryCounts Database::counts() {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    LibraryCounts c;
    {
        Stmt s(db_, "SELECT COUNT(*) FROM tracks");
        if (s.step()) c.tracks = s.i64(0);
    }
    {
        Stmt s(db_, "SELECT COUNT(*) FROM tracks t WHERE NOT EXISTS "
                    "(SELECT 1 FROM locations l WHERE l.track_id = t.id AND l.missing = 0)");
        if (s.step()) c.missing = s.i64(0);
    }
    if (archive_attached_) {
        Stmt s(db_, "SELECT COUNT(*) FROM archive.tracks");
        if (s.step()) c.archived = s.i64(0);
    }
    return c;
}

int Database::archive_missing(int* kept) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    if (kept) *kept = 0;
    if (!archive_attached_) return 0;
    std::vector<long> ids;
    {
        Stmt s(db_, "SELECT t.id, EXISTS(SELECT 1 FROM subsongs s WHERE s.track_id = t.id AND ("
                    "  s.id IN (SELECT subsong_id FROM playlist_items) OR s.id IN (SELECT subsong_id FROM queue))) "
                    "FROM tracks t WHERE NOT EXISTS "
                    "(SELECT 1 FROM locations l WHERE l.track_id = t.id AND l.missing = 0)");
        while (s.step()) {
            // Tracks in a playlist or the queue stay, so those keep working.
            if (s.i64(1)) {
                if (kept) ++*kept;
            } else {
                ids.push_back(s.i64(0));
            }
        }
    }
    if (ids.empty()) return 0;
    exec("BEGIN");
    for (long id : ids) {
        Stmt t(db_, "INSERT INTO archive.tracks(content_hash, format, title, author, channels, subsong_count, default_subsong, added_at, hidden) "
                    "SELECT content_hash, format, title, author, channels, subsong_count, default_subsong, added_at, hidden FROM main.tracks WHERE id = ? "
                    "ON CONFLICT(content_hash) DO NOTHING");
        t.bind(1, id).run();
        long aid = 0;
        {
            Stmt q(db_, "SELECT a.id FROM archive.tracks a JOIN main.tracks t ON t.content_hash = a.content_hash WHERE t.id = ?");
            q.bind(1, id);
            if (q.step()) aid = q.i64(0);
        }
        if (!aid) continue;
        copy_track(id, aid, "main", "archive");
        Stmt d(db_, "DELETE FROM main.tracks WHERE id = ?");
        d.bind(1, id).run();
    }
    exec("COMMIT");
    exec("VACUUM main");
    return static_cast<int>(ids.size());
}

// Copies subsongs (with ratings), plays and locations of track `from` in
// schema `src` onto track `to` in schema `dst`.
void Database::copy_track(long from, long to, const std::string& src, const std::string& dst) {
    std::string sql = "SELECT id, subsong, title, duration_ms, rating, number FROM " + src + ".subsongs WHERE track_id = ? ORDER BY subsong < 0, subsong";
    // Matched by the track number inside the file, as in store_subsongs().
    std::string find = "SELECT id FROM " + dst + ".subsongs WHERE track_id = ? AND COALESCE(number, subsong) = ? ORDER BY subsong = ? DESC LIMIT 1";
    std::string rate = "UPDATE " + dst + ".subsongs SET rating = COALESCE(?, rating) WHERE id = ?";
    std::string add = "INSERT INTO " + dst + ".subsongs(track_id, subsong, title, duration_ms, rating, number) "
                      "SELECT ?1, CASE WHEN EXISTS (SELECT 1 FROM " + dst + ".subsongs WHERE track_id = ?1 AND subsong = ?2) "
                      "THEN (SELECT MIN(0, MIN(subsong)) - 1 FROM " + dst + ".subsongs WHERE track_id = ?1) ELSE ?2 END, ?3, ?4, ?5, ?6";
    Stmt subs(db_, sql.c_str());
    subs.bind(1, from);
    while (subs.step()) {
        long sid = subs.i64(0), place = subs.i64(1);
        long number = subs.null(5) ? place : subs.i64(5);
        Stmt f(db_, find.c_str());
        f.bind(1, to).bind(2, number).bind(3, place);
        long to_id = f.step() ? f.i64(0) : 0;
        if (to_id) {
            Stmt u(db_, rate.c_str());
            if (subs.null(4)) u.bind_null(1); else u.bind(1, subs.i64(4));
            u.bind(2, to_id).run();
        } else {
            Stmt u(db_, add.c_str());
            u.bind(1, to).bind(2, place).bind(3, subs.text(2));
            if (subs.null(3)) u.bind_null(4); else u.bind(4, subs.i64(3));
            if (subs.null(4)) u.bind_null(5); else u.bind(5, subs.i64(4));
            u.bind(6, number).run();
            Stmt last(db_, "SELECT last_insert_rowid()");
            if (last.step()) to_id = last.i64(0);
        }
        std::string pl = "INSERT INTO " + dst + ".plays(subsong_id, played_at) SELECT ?, played_at FROM " + src +
                         ".plays WHERE subsong_id = ? AND played_at NOT IN (SELECT played_at FROM " + dst +
                         ".plays WHERE subsong_id = ?) ORDER BY played_at";
        Stmt p(db_, pl.c_str());
        p.bind(1, to_id).bind(2, sid).bind(3, to_id).run();
    }
    std::string loc = "INSERT INTO " + dst + ".locations(track_id, path, dir, size, mtime, last_seen, track_list, missing) "
                      "SELECT ?, path, dir, size, mtime, last_seen, track_list, 1 FROM " + src + ".locations WHERE track_id = ? "
                      "ON CONFLICT(path) DO NOTHING";
    Stmt l(db_, loc.c_str());
    l.bind(1, to).bind(2, from).run();
}

void Database::restore_from_archive(const std::string& content_hash, long track_id) {
    if (!archive_attached_) return;
    long aid = 0;
    {
        Stmt q(db_, "SELECT id FROM archive.tracks WHERE content_hash = ?");
        q.bind(1, content_hash);
        if (q.step()) aid = q.i64(0);
    }
    if (!aid) return;
    copy_track(aid, track_id, "archive", "main");
    {
        // It was first added back then, not now.
        Stmt u(db_, "UPDATE main.tracks SET (added_at, hidden) = (SELECT added_at, hidden FROM archive.tracks WHERE id = ?) WHERE id = ?");
        u.bind(1, aid).bind(2, track_id).run();
    }
    Stmt d(db_, "DELETE FROM archive.tracks WHERE id = ?");
    d.bind(1, aid).run();
}

std::vector<RatedPath> Database::rated_paths(int min_rating) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    std::vector<RatedPath> out;
    std::vector<std::string> schemas = {"main"};
    if (archive_attached_) schemas.push_back("archive");
    for (auto& sc : schemas) {
        std::string sql = "SELECT s.rating, l.path, s.subsong, t.subsong_count, t.title, t.format, l.missing FROM " + sc +
                          ".subsongs s JOIN " + sc + ".tracks t ON t.id = s.track_id JOIN " + sc +
                          ".locations l ON l.track_id = s.track_id WHERE s.rating >= ? AND s.subsong >= 0 ORDER BY l.path, s.subsong";
        Stmt s(db_, sql.c_str());
        s.bind(1, min_rating);
        while (s.step()) {
            RatedPath r;
            r.rating = static_cast<int>(s.i64(0));
            r.path = s.text(1);
            r.subsong = static_cast<int>(s.i64(2));
            r.subsong_count = static_cast<int>(s.i64(3));
            r.title = s.text(4);
            r.format = s.text(5);
            r.where = sc == "archive" ? "archived" : s.i64(6) ? "missing" : "present";
            out.push_back(r);
        }
    }
    return out;
}

std::vector<std::string> Database::missing_paths() {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    std::vector<std::string> out;
    std::string sql = "SELECT path FROM main.locations WHERE missing = 1";
    if (archive_attached_) sql += " UNION SELECT path FROM archive.locations";
    sql += " ORDER BY 1";
    Stmt s(db_, sql.c_str());
    while (s.step()) out.push_back(s.text(0));
    return out;
}

// ---- hidden files ------------------------------------------------------

void Database::set_hidden(const std::string& path, bool hidden) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    Stmt s(db_, "UPDATE tracks SET hidden = ? WHERE id = (SELECT track_id FROM locations WHERE path = ?)");
    s.bind(1, hidden ? 1 : 0).bind(2, path).run();
}

bool Database::is_hidden(const std::string& path) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    Stmt s(db_, "SELECT t.hidden FROM tracks t JOIN locations l ON l.track_id = t.id WHERE l.path = ?");
    s.bind(1, path);
    return s.step() && s.i64(0);
}

bool Database::is_hidden(long subsong_id) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    Stmt s(db_, "SELECT t.hidden FROM tracks t JOIN subsongs s ON s.track_id = t.id WHERE s.id = ?");
    s.bind(1, subsong_id);
    return s.step() && s.i64(0);
}

// ---- ratings and history -----------------------------------------------

void Database::set_rating(long subsong_id, int rating) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    Stmt s(db_, "UPDATE subsongs SET rating = ? WHERE id = ?");
    if (rating >= 1 && rating <= 5) s.bind(1, rating);
    else s.bind_null(1);
    s.bind(2, subsong_id).run();
}

void Database::record_play(long subsong_id, double at) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    Stmt s(db_, "INSERT INTO plays(subsong_id, played_at) VALUES (?, ?)");
    s.bind(1, subsong_id).bind(2, at > 0 ? at : now_seconds()).run();
}

std::vector<double> Database::last_plays(long subsong_id) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    Stmt s(db_, "SELECT played_at FROM plays WHERE subsong_id = ? ORDER BY played_at DESC, id DESC");
    s.bind(1, subsong_id);
    std::vector<double> out;
    while (s.step()) out.push_back(s.dbl(0));
    return out;
}

// ---- playlists ---------------------------------------------------------

long Database::create_playlist(const std::string& name) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    Stmt s(db_, "INSERT INTO playlists(name, created_at) VALUES (?, ?)");
    s.bind(1, name).bind(2, now_seconds()).run();
    return static_cast<long>(sqlite3_last_insert_rowid(db_));
}

std::string Database::next_playlist_name() {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    std::set<std::string> names;
    Stmt s(db_, "SELECT name FROM playlists");
    while (s.step()) names.insert(s.text(0));
    for (int n = 1;; ++n) {
        std::string name = "Playlist " + std::to_string(n);
        if (!names.count(name)) return name;
    }
}

std::vector<PlaylistRow> Database::playlists() {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    Stmt s(db_, "SELECT p.id, p.name, COUNT(i.id) FROM playlists p LEFT JOIN playlist_items i ON i.playlist_id = p.id "
                "GROUP BY p.id ORDER BY p.name");
    std::vector<PlaylistRow> out;
    while (s.step()) out.push_back({s.i64(0), s.text(1), static_cast<int>(s.i64(2))});
    return out;
}

std::vector<long> Database::starred(int min, int max) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    Stmt s(db_, "SELECT s.id FROM subsongs s JOIN locations l ON l.track_id = s.track_id AND l.missing = 0 "
                "WHERE s.rating BETWEEN ? AND ? AND s.subsong >= 0 "
                "GROUP BY s.id ORDER BY s.rating DESC, MIN(l.path) COLLATE NOCASE, s.subsong");
    s.bind(1, min).bind(2, max);
    std::vector<long> out;
    while (s.step()) out.push_back(s.i64(0));
    return out;
}

std::vector<long> Database::auto_playlist(const PlaylistRow& pl) {
    if (pl.min_stars > 0) return starred(pl.min_stars, pl.max_stars);
    // Only the last 10 plays of a tune are kept, so "most played" counts up to 10.
    const char* played = "SELECT s.id FROM plays p JOIN subsongs s ON s.id = p.subsong_id "
                         "WHERE s.subsong >= 0 AND EXISTS (SELECT 1 FROM locations l WHERE l.track_id = s.track_id AND l.missing = 0) "
                         "GROUP BY s.id ";
    std::string sql;
    switch (pl.history) {
        case PlaylistRow::Auto::MostPlayed: sql = std::string(played) + "ORDER BY COUNT(*) DESC, MAX(p.played_at) DESC LIMIT 100"; break;
        case PlaylistRow::Auto::Recent: sql = std::string(played) + "ORDER BY MAX(p.played_at) DESC LIMIT 100"; break;
        case PlaylistRow::Auto::Once: sql = std::string(played) + "HAVING COUNT(*) = 1 ORDER BY MAX(p.played_at) DESC LIMIT 500"; break;
        case PlaylistRow::Auto::Never:
            // One row per file: its default tune, when none of its tunes has played.
            sql = "SELECT s.id FROM tracks t JOIN subsongs s ON s.track_id = t.id "
                  "AND s.subsong = CASE WHEN t.default_subsong < t.subsong_count THEN t.default_subsong ELSE 0 END "
                  "JOIN locations l ON l.track_id = t.id AND l.missing = 0 "
                  "WHERE NOT EXISTS (SELECT 1 FROM plays p JOIN subsongs o ON o.id = p.subsong_id WHERE o.track_id = t.id) "
                  "GROUP BY s.id ORDER BY MIN(l.path) COLLATE NOCASE LIMIT 500";
            break;
        default: return {};
    }
    std::lock_guard<std::recursive_mutex> lock(mu_);
    Stmt s(db_, sql.c_str());
    std::vector<long> out;
    while (s.step()) out.push_back(s.i64(0));
    return out;
}

std::vector<SearchHit> Database::search(const std::string& text, SearchBy by, const std::string& folder, bool subfolders,
                                        size_t limit) {
    // Each word becomes one or more patterns: a "?" stands for one character
    // or none, so a word with them tries both.
    std::vector<std::vector<std::string>> words;
    for (size_t i = 0; i < text.size();) {
        size_t e = std::min(text.find(' ', i), text.size());
        if (e > i) {
            std::vector<std::string> forms = {""};
            int marks = 0;
            for (char c : text.substr(i, e - i)) {
                if (c != '?') {
                    std::string one = like_prefix(std::string(1, c));
                    one.pop_back();  // like_prefix adds a trailing %
                    for (auto& f : forms) f += one;
                } else if (++marks <= 4) {
                    std::vector<std::string> more;
                    for (auto& f : forms) {
                        more.push_back(f);
                        more.push_back(f + "_");
                    }
                    forms.swap(more);
                } else {
                    for (auto& f : forms) f += "_";
                }
            }
            for (auto& f : forms) f = "%" + f + "%";
            words.push_back(forms);
        }
        i = e + 1;
    }
    std::vector<SearchHit> out;
    if (words.empty()) return out;

    const std::string file = "substr(l.path, length(l.dir) + 2)";
    const std::string title = "COALESCE(NULLIF(t.title, ''), " + file + ")";
    // One row stands for the file as a whole; its other subsongs are found by
    // their own names.
    const std::string whole = "s.subsong = CASE WHEN t.default_subsong < t.subsong_count THEN t.default_subsong ELSE 0 END";
    std::vector<std::string> patterns;
    for (auto& w : words) patterns.insert(patterns.end(), w.begin(), w.end());
    auto all_words = [&](const std::string& field) {
        std::string sql;
        int k = 0;
        for (size_t i = 0; i < words.size(); ++i) {
            sql += i ? " AND (" : "((";
            for (size_t f = 0; f < words[i].size(); ++f)
                sql += (f ? " OR " : "") + field + " LIKE ?" + std::to_string(++k) + " ESCAPE '\\'";
            sql += ")";
        }
        return sql + ")";
    };
    std::string field = by == SearchBy::Artist ? "t.author" : by == SearchBy::File ? file : title;
    std::string where = "(" + whole + " AND " + all_words(field) + ")";
    if (by == SearchBy::Title) where += " OR (t.subsong_count > 1 AND s.title <> '' AND " + all_words("s.title") + ")";
    int n = static_cast<int>(patterns.size());
    std::string scope;
    if (!folder.empty()) {
        scope = "(l.dir = ?" + std::to_string(n + 1);
        if (subfolders) scope += " OR l.dir LIKE ?" + std::to_string(n + 2) + " ESCAPE '\\'";
        scope += ") AND ";
    } else if (!subfolders) {
        return out;
    }
    std::string sql = "SELECT l.path, " + title + ", s.title, t.author, t.format, s.subsong, " + whole + " AND " + all_words(field) +
                      " AS file_hit, t.hidden FROM locations l JOIN tracks t ON t.id = l.track_id JOIN subsongs s ON s.track_id = t.id "
                      "WHERE l.missing = 0 AND s.subsong >= 0 AND " + scope + "(" + where + ") "
                      "ORDER BY " + (by == SearchBy::File ? file : by == SearchBy::Artist ? "t.author COLLATE NOCASE, " + title : title) +
                      " COLLATE NOCASE, l.path, s.subsong";

    std::lock_guard<std::recursive_mutex> lock(mu_);
    Stmt s(db_, sql.c_str());
    for (int i = 0; i < n; ++i) s.bind(i + 1, patterns[static_cast<size_t>(i)]);
    if (!folder.empty()) {
        s.bind(n + 1, folder);
        if (subfolders) s.bind(n + 2, like_prefix(folder + "/"));
    }
    while (out.size() < limit && s.step()) {
        SearchHit hit;
        hit.path = s.text(0);
        if (!is_listed(hit.path)) continue;
        hit.title = s.text(1);
        hit.artist = s.text(3);
        hit.format = s.text(4);
        hit.hidden = s.i64(7) != 0;
        if (!s.i64(6)) {
            hit.subsong = static_cast<int>(s.i64(5));
            hit.title = s.text(2) + "  (" + hit.title + ")";
        }
        out.push_back(hit);
    }
    return out;
}

std::vector<long> Database::playlist_items(long playlist_id) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    Stmt s(db_, "SELECT subsong_id FROM playlist_items WHERE playlist_id = ? ORDER BY position, id");
    s.bind(1, playlist_id);
    std::vector<long> out;
    while (s.step()) out.push_back(s.i64(0));
    return out;
}

void Database::add_to_playlist(long playlist_id, const std::vector<long>& ids) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    exec("BEGIN");
    long start = 0;
    {
        Stmt s(db_, "SELECT COALESCE(MAX(position), -1) + 1 FROM playlist_items WHERE playlist_id = ?");
        s.bind(1, playlist_id);
        if (s.step()) start = s.i64(0);
    }
    Stmt s(db_, "INSERT INTO playlist_items(playlist_id, subsong_id, position) VALUES (?,?,?)");
    for (size_t i = 0; i < ids.size(); ++i) {
        s.bind(1, playlist_id).bind(2, ids[i]).bind(3, start + static_cast<long>(i)).run();
        s.reset();
    }
    exec("COMMIT");
}

std::vector<QueueItem> Database::playlist_entries(long playlist_id) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    Stmt s(db_, "SELECT subsong_id, grp, folder, off, ord, sort FROM playlist_items WHERE playlist_id = ? ORDER BY position, id");
    s.bind(1, playlist_id);
    std::vector<QueueItem> out;
    while (s.step()) out.push_back(read_item(s));
    return out;
}

void Database::set_playlist_entries(long playlist_id, const std::vector<QueueItem>& items) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    exec("BEGIN");
    {
        Stmt d(db_, "DELETE FROM playlist_items WHERE playlist_id = ?");
        d.bind(1, playlist_id).run();
    }
    Stmt s(db_, "INSERT INTO playlist_items(position, subsong_id, grp, folder, off, ord, sort, playlist_id) VALUES (?, ?, ?, ?, ?, ?, ?, ?)");
    for (size_t i = 0; i < items.size(); ++i) {
        s.bind(1, static_cast<long>(i));
        bind_item(s, 2, items[i]);
        s.bind(8, playlist_id);
        s.run();
        s.reset();
    }
    exec("COMMIT");
}

void Database::add_playlist_entries(long playlist_id, std::vector<QueueItem> items) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    auto all = playlist_entries(playlist_id);
    long top = 0;
    for (auto& e : all) top = std::max(top, e.group);
    std::map<long, long> renumber;
    for (auto& e : items) {
        if (!e.group) continue;
        auto it = renumber.find(e.group);
        if (it == renumber.end()) it = renumber.emplace(e.group, ++top).first;
        e.group = it->second;
    }
    all.insert(all.end(), items.begin(), items.end());
    set_playlist_entries(playlist_id, all);
}

void Database::rename_playlist(long playlist_id, const std::string& name) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    Stmt s(db_, "UPDATE playlists SET name = ? WHERE id = ?");
    s.bind(1, name).bind(2, playlist_id).run();
}

void Database::delete_playlist(long playlist_id) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    Stmt s(db_, "DELETE FROM playlists WHERE id = ?");
    s.bind(1, playlist_id).run();
}

// ---- queue -------------------------------------------------------------

std::vector<QueueItem> Database::queue() {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    Stmt s(db_, "SELECT subsong_id, grp, folder, off, ord, sort FROM queue ORDER BY position");
    std::vector<QueueItem> out;
    while (s.step()) out.push_back(read_item(s));
    return out;
}

std::set<long> Database::hidden_in_queue() {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    Stmt s(db_, "SELECT q.subsong_id FROM queue q JOIN subsongs s ON s.id = q.subsong_id "
                "JOIN tracks t ON t.id = s.track_id WHERE t.hidden");
    std::set<long> out;
    while (s.step()) out.insert(s.i64(0));
    return out;
}

void Database::set_queue(const std::vector<QueueItem>& items) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    exec("BEGIN");
    exec("DELETE FROM queue");
    Stmt s(db_, "INSERT INTO queue(position, subsong_id, grp, folder, off, ord, sort) VALUES (?, ?, ?, ?, ?, ?, ?)");
    for (size_t i = 0; i < items.size(); ++i) {
        s.bind(1, static_cast<long>(i));
        bind_item(s, 2, items[i]);
        s.run();
        s.reset();
    }
    exec("COMMIT");
}

int Database::queue_position() {
    std::string v = get_setting("queue_position");
    return v.empty() ? -1 : atoi(v.c_str());
}

void Database::set_queue_position(int index) { set_setting("queue_position", std::to_string(index)); }

// ---- shuffle -----------------------------------------------------------

std::set<std::pair<std::string, int>> Database::shuffle_played(const std::string& scope) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    Stmt s(db_, "SELECT path, subsong FROM shuffle_played WHERE scope = ?");
    s.bind(1, scope);
    std::set<std::pair<std::string, int>> out;
    while (s.step()) out.insert({s.text(0), static_cast<int>(s.i64(1))});
    return out;
}

void Database::shuffle_mark(const std::string& scope, const std::string& path, int subsong) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    Stmt s(db_, "INSERT OR IGNORE INTO shuffle_played(scope, path, subsong) VALUES (?,?,?)");
    s.bind(1, scope).bind(2, path).bind(3, subsong).run();
}

void Database::shuffle_reset(const std::string& scope) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    Stmt s(db_, "DELETE FROM shuffle_played WHERE scope = ?");
    s.bind(1, scope).run();
}

// ---- settings ----------------------------------------------------------

std::string Database::get_setting(const std::string& key, const std::string& fallback) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    Stmt s(db_, "SELECT value FROM settings WHERE key = ?");
    s.bind(1, key);
    return s.step() && !s.null(0) ? s.text(0) : fallback;
}

void Database::set_setting(const std::string& key, const std::string& value) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    Stmt s(db_, "INSERT INTO settings(key, value) VALUES (?, ?) ON CONFLICT(key) DO UPDATE SET value = excluded.value");
    s.bind(1, key).bind(2, value).run();
}

}  // namespace tp
