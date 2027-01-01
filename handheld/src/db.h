// SQLite storage: tracks, where they live, subsongs with ratings, play history,
// playlists, the queue and shuffle progress. Same schema as the Pi build
// (trackerpals/library/db.py).
//
// Ratings and history belong to a subsong of a track, and a track is identified
// by its content hash, so they survive renaming or moving a file.
#pragma once

#include <map>
#include <mutex>
#include <set>
#include <string>
#include <utility>
#include <vector>

struct sqlite3;
struct sqlite3_stmt;

namespace tp {

struct Probe;

struct SubsongRow {
    long id = 0;
    long track_id = 0;
    int subsong = 0;
    std::string title;
    double duration = 0;     // 0 = unknown
    int rating = 0;          // 0 = unrated, else 1..5
    double last_played = 0;  // 0 = never
};

struct PlaylistRow {
    long id = 0;
    std::string name;
    int count = 0;
    int min_stars = 0, max_stars = 0;  // set for the built-in star lists
    // The built-in lists that fill themselves from play history.
    enum class Auto { None, MostPlayed, Recent, Never, Once };
    Auto history = Auto::None;
    bool dynamic() const { return min_stars > 0 || history != Auto::None; }
};

enum class SearchBy { Title, Artist, File };

struct SearchHit {
    std::string path, title, artist, format;
    int subsong = -1;  // -1 = the file as a whole
    bool hidden = false;
};

struct FileStats {
    double last_played = 0;
    int rating = 0;
    int subsong_count = 1;
    bool hidden = false;
    // HES and KSS files can't say how many tunes they hold: without a track
    // list they count as 256, most of them silent.
    bool guessed = false;
    // How many tunes a folder or random play takes from this file.
    int playable_count() const { return guessed ? 1 : subsong_count; }
};

struct Described {
    std::string title, file, format, path;  // path empty when the file is missing
    int rating = 0;
    int subsong = 0;
    double duration = 0;
    bool hidden = false;
};

struct FileFacts {
    long size = 0;
    double mtime = 0;     // the file's own date
    double added_at = 0;  // when TrackerPals first indexed it; 0 = before that was recorded
};

// One queue entry. Tunes added with a folder share a group number, so the
// queue can show them folded under the folder's name.
struct QueueItem {
    long id = 0;     // subsong
    long group = 0;  // 0 = added on its own
    std::string folder;  // for a playlist, kPlaylistSource and its name
    bool off = false;    // turned off: stays in the list, greyed, and is not played
    // The order a group was added in, kept while the group is sorted another way.
    int order = 0;
    int sort = 0;        // how the group is sorted: a BlockSort
};
// The orders a group in the queue or a playlist can be put in.
enum class BlockSort { Custom, AZ, ZA, TypeAZ, TypeZA };
const char* block_sort_label(int sort);
const char* const kPlaylistSource = "playlist://";

// What a folder holds, its subfolders included, as far as the index knows.
struct FolderSummary {
    long files = 0, tunes = 0;   // tunes: subsongs counted one by one
    long timed = 0;              // tunes whose length is known
    double seconds = 0;          // their lengths added up
    long hidden = 0;             // files
    long subfolders = 0;         // folders with tunes in them, at any depth
    long direct_subfolders = 0;  // folders with tunes in them, one level down
    std::vector<std::pair<std::string, long>> formats;  // most files first
};

struct LibraryCounts {
    long tracks = 0;    // in the main database
    long missing = 0;   // of those, with no file on the card
    long archived = 0;  // moved to the archive database
};

struct RatedPath {
    int rating = 0;
    std::string path, title, format;
    int subsong = 0, subsong_count = 1;
    std::string where;  // present, missing or archived
};

struct Location {
    long track_id = 0;
    long size = 0;
    double mtime = 0;
    std::string track_list;  // signature of the .m3u it was indexed with
};

class Database {
public:
    explicit Database(const std::string& path);
    ~Database();
    bool ok() const { return db_ != nullptr; }
    const std::string& error() const { return error_; }

    // library
    bool location(const std::string& path, Location& out);
    void touch_location(const std::string& path);
    long upsert_file(const std::string& path, const std::string& root, long size, double mtime,
                     const std::string& content_hash, const Probe& probe, const std::string& track_list = "");
    void remove_location(const std::string& path);
    void mark_missing(const std::vector<std::string>& paths);
    std::vector<std::string> locations_under(const std::string& folder);
    FolderSummary folder_summary(const std::string& folder);
    std::vector<SubsongRow> subsongs_for_path(const std::string& path);
    bool subsong(long subsong_id, SubsongRow& out);
    long subsong_id(const std::string& path, int subsong);  // 0 if unknown
    int default_subsong(long track_id);
    bool resolve(long subsong_id, std::string& path, int& subsong);  // a playable path right now
    bool describe(long subsong_id, Described& out);
    bool file_facts(const std::string& path, FileFacts& out);
    std::map<std::string, FileStats> folder_stats(const std::string& folder);

    // missing files, the archive database, exports
    bool attach_archive(const std::string& path);
    LibraryCounts counts();
    // Moves tracks with no file on the card to the archive. Returns how many;
    // `kept` counts those left because a playlist or the queue uses them.
    int archive_missing(int* kept = nullptr);
    std::vector<RatedPath> rated_paths(int min_rating);  // main and archive
    std::vector<std::string> missing_paths();             // main and archive

    // Hidden files stay in every list but are never played from the queue, a
    // playlist or random play. Kept with the track, so it survives a rename.
    void set_hidden(const std::string& path, bool hidden);
    bool is_hidden(const std::string& path);
    bool is_hidden(long subsong_id);

    // ratings and history
    void set_rating(long subsong_id, int rating);  // 0 clears
    void record_play(long subsong_id, double at = 0);
    std::vector<double> last_plays(long subsong_id);

    // playlists
    long create_playlist(const std::string& name);
    std::string next_playlist_name();
    std::vector<PlaylistRow> playlists();
    std::vector<long> playlist_items(long playlist_id);
    void add_to_playlist(long playlist_id, const std::vector<long>& subsong_ids);
    // A playlist's tunes with their groups, as the queue keeps them.
    std::vector<QueueItem> playlist_entries(long playlist_id);
    void set_playlist_entries(long playlist_id, const std::vector<QueueItem>& items);
    // Adds at the end; the groups get numbers of their own in that playlist.
    void add_playlist_entries(long playlist_id, std::vector<QueueItem> items);
    void delete_playlist(long playlist_id);
    void rename_playlist(long playlist_id, const std::string& name);
    // Tunes on the card rated from `min` to `max` stars, most stars first.
    std::vector<long> starred(int min, int max);
    // The tunes of a built-in list: by stars or by play history.
    std::vector<long> auto_playlist(const PlaylistRow& pl);

    // Tunes on the card with every word of `text` in one field, up to `limit`.
    // Under `folder` ("" = everywhere), with or without its subfolders.
    std::vector<SearchHit> search(const std::string& text, SearchBy by, const std::string& folder, bool subfolders, size_t limit);

    // queue
    std::vector<QueueItem> queue();
    std::set<long> hidden_in_queue();  // subsong ids
    void set_queue(const std::vector<QueueItem>& items);
    int queue_position();
    void set_queue_position(int index);

    // shuffle
    std::set<std::pair<std::string, int>> shuffle_played(const std::string& scope);
    void shuffle_mark(const std::string& scope, const std::string& path, int subsong);
    void shuffle_reset(const std::string& scope);

    // settings
    std::string get_setting(const std::string& key, const std::string& fallback = "");
    void set_setting(const std::string& key, const std::string& value);

private:
    class Stmt;
    static QueueItem read_item(Stmt& s);
    static void bind_item(Stmt& s, int first, const QueueItem& q);
    void exec(const char* sql);
    void store_subsongs(long track_id, const Probe& probe);
    void copy_track(long from, long to, const std::string& src, const std::string& dst);
    void restore_from_archive(const std::string& content_hash, long track_id);
    std::vector<SubsongRow> subsong_rows(const std::string& where, const std::vector<std::string>& args);

    sqlite3* db_ = nullptr;
    std::string error_;
    bool archive_attached_ = false;
    std::recursive_mutex mu_;  // one connection, shared by the UI and scanner threads
};

double now_seconds();  // wall clock, for play times

}  // namespace tp
