#include "db.h"

#include <sqlite3.h>
#include <sys/stat.h>
#include <sys/time.h>

#include <algorithm>

#include "engines.h"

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

bool exists(const std::string& path) {
    struct stat st;
    return stat(path.c_str(), &st) == 0;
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
    Stmt s(db_, "SELECT track_id, size, mtime FROM locations WHERE path = ?");
    s.bind(1, path);
    if (!s.step()) return false;
    out.track_id = s.i64(0);
    out.size = s.i64(1);
    out.mtime = s.dbl(2);
    return true;
}

void Database::touch_location(const std::string& path) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    Stmt s(db_, "UPDATE locations SET last_seen = ? WHERE path = ?");
    s.bind(1, now_seconds()).bind(2, path).run();
}

long Database::upsert_file(const std::string& path, const std::string& root, long size, double mtime,
                           const std::string& content_hash, const Probe& probe) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    exec("BEGIN");
    long track_id = 0;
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
        Stmt s(db_, "INSERT INTO tracks(content_hash, format, title, author, channels, subsong_count, default_subsong) VALUES (?,?,?,?,?,?,?)");
        s.bind(1, content_hash).bind(2, probe.format).bind(3, probe.title).bind(4, probe.author)
            .bind(5, probe.channels).bind(6, count).bind(7, probe.default_subsong).run();
        track_id = static_cast<long>(sqlite3_last_insert_rowid(db_));
    }
    {
        Stmt s(db_, "INSERT INTO subsongs(track_id, subsong, title, duration_ms) VALUES (?,?,?,?) "
                    "ON CONFLICT(track_id, subsong) DO UPDATE SET title=excluded.title, duration_ms=excluded.duration_ms");
        for (auto& sub : probe.subsongs) {
            s.bind(1, track_id).bind(2, sub.index).bind(3, sub.title);
            if (sub.duration > 0) s.bind(4, static_cast<long>(sub.duration * 1000));
            else s.bind_null(4);
            s.run();
            s.reset();
        }
        if (probe.subsongs.empty()) {
            Stmt i(db_, "INSERT OR IGNORE INTO subsongs(track_id, subsong) VALUES (?, 0)");
            i.bind(1, track_id).run();
        }
    }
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
        Stmt s(db_, "INSERT INTO locations(track_id, root_id, path, dir, size, mtime, last_seen) VALUES (?,?,?,?,?,?,?) "
                    "ON CONFLICT(path) DO UPDATE SET track_id=excluded.track_id, root_id=excluded.root_id, "
                    "size=excluded.size, mtime=excluded.mtime, last_seen=excluded.last_seen");
        s.bind(1, track_id);
        if (root_id) s.bind(2, root_id);
        else s.bind_null(2);
        s.bind(3, path).bind(4, dir_of(path)).bind(5, size).bind(6, mtime).bind(7, now_seconds()).run();
    }
    exec("COMMIT");
    return track_id;
}

void Database::remove_location(const std::string& path) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    Stmt s(db_, "DELETE FROM locations WHERE path = ?");
    s.bind(1, path).run();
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
    return subsong_rows("JOIN locations l ON l.track_id = s.track_id WHERE l.path = ?", {path});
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
                "WHERE s.id = ? ORDER BY l.last_seen DESC");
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
    Stmt s(db_, "SELECT s.subsong, s.title, s.rating, s.duration_ms, t.title, t.format, t.subsong_count "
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
        title += " #" + std::to_string(out.subsong + 1);
        if (!sub_title.empty()) title += " " + sub_title;
    }
    out.title = title;
    return true;
}

std::map<std::string, FileStats> Database::folder_stats(const std::string& folder) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    Stmt s(db_, "SELECT l.path, MAX(p.played_at), MAX(s.rating), t.subsong_count FROM locations l "
                "JOIN tracks t ON t.id = l.track_id JOIN subsongs s ON s.track_id = l.track_id "
                "LEFT JOIN plays p ON p.subsong_id = s.id WHERE l.dir = ? GROUP BY l.path");
    s.bind(1, folder);
    std::map<std::string, FileStats> out;
    while (s.step()) {
        FileStats f;
        f.last_played = s.null(1) ? 0 : s.dbl(1);
        f.rating = s.null(2) ? 0 : static_cast<int>(s.i64(2));
        f.subsong_count = std::max(1, static_cast<int>(s.i64(3)));
        out[s.text(0)] = f;
    }
    return out;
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

void Database::delete_playlist(long playlist_id) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    Stmt s(db_, "DELETE FROM playlists WHERE id = ?");
    s.bind(1, playlist_id).run();
}

// ---- queue -------------------------------------------------------------

std::vector<long> Database::queue() {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    Stmt s(db_, "SELECT subsong_id FROM queue ORDER BY position");
    std::vector<long> out;
    while (s.step()) out.push_back(s.i64(0));
    return out;
}

void Database::set_queue(const std::vector<long>& ids) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    exec("BEGIN");
    exec("DELETE FROM queue");
    Stmt s(db_, "INSERT INTO queue(position, subsong_id) VALUES (?, ?)");
    for (size_t i = 0; i < ids.size(); ++i) {
        s.bind(1, static_cast<long>(i)).bind(2, ids[i]).run();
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
