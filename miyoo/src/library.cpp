#include "library.h"

#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <set>

#include "engines.h"
#include "md5.h"

namespace tp {

namespace {

bool is_dir(const std::string& p) {
    struct stat st;
    return stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

struct DirEntry {
    std::string name, path;
    bool dir;
};

std::vector<DirEntry> read_dir(const std::string& folder) {
    std::vector<DirEntry> out;
    DIR* d = opendir(folder.c_str());
    if (!d) return out;
    while (dirent* e = readdir(d)) {
        if (e->d_name[0] == '.') continue;
        std::string p = folder + "/" + e->d_name;
        struct stat st;
        if (stat(p.c_str(), &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) out.push_back({e->d_name, p, true});
        else if (S_ISREG(st.st_mode)) out.push_back({e->d_name, p, false});
    }
    closedir(d);
    return out;
}

void walk(const std::string& folder, int depth, std::vector<std::string>& files,
          const std::atomic<bool>* stop = nullptr) {
    if (depth > 16 || (stop && *stop)) return;
    std::vector<DirEntry> entries = read_dir(folder);
    std::sort(entries.begin(), entries.end(), [](const DirEntry& a, const DirEntry& b) { return natural_less(a.name, b.name); });
    for (auto& e : entries)
        if (!e.dir && is_playable(e.path)) files.push_back(e.path);
    for (auto& e : entries)
        if (e.dir) walk(e.path, depth + 1, files, stop);
}

std::string dir_of(const std::string& path) {
    size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? "" : path.substr(0, slash);
}

}  // namespace

// ---- scanning ----------------------------------------------------------

long Scanner::index_file(const std::string& path, const std::string& root) {
    struct stat st;
    if (stat(path.c_str(), &st) != 0) return 0;
    Location known;
    if (db_.location(path, known) && known.size == static_cast<long>(st.st_size) &&
        known.mtime == static_cast<double>(st.st_mtime)) {
        db_.touch_location(path);
        return known.track_id;
    }
    if (!is_playable(path)) return 0;
    Probe p;
    std::string err;
    if (!probe(path, p, err)) return 0;
    std::string hash = md5_file(path);
    if (hash.empty()) return 0;
    return db_.upsert_file(path, root, static_cast<long>(st.st_size), static_cast<double>(st.st_mtime), hash, p);
}

int Scanner::scan(const std::string& root, const std::atomic<bool>& stop, std::string* status) {
    if (!is_dir(root)) return 0;
    std::vector<std::string> files;
    walk(root, 0, files, &stop);
    std::set<std::string> seen;
    int count = 0;
    for (auto& f : files) {
        if (stop) return count;
        if (index_file(f, root)) {
            seen.insert(f);
            ++count;
            if (status && count % 10 == 0)
                *status = "Indexing " + std::to_string(count) + "/" + std::to_string(files.size());
        }
    }
    for (auto& stale : db_.locations_under(root))
        if (!seen.count(stale)) db_.remove_location(stale);
    return count;
}

BackgroundScanner::BackgroundScanner(Scanner& scanner, std::vector<std::string> roots)
    : scanner_(scanner), roots_(std::move(roots)) {}

BackgroundScanner::~BackgroundScanner() {
    stop_ = true;
    if (thread_.joinable()) thread_.join();
}

void BackgroundScanner::start() { thread_ = std::thread([this] { run(); }); }
void BackgroundScanner::request_rescan() { rescan_ = true; }

std::string BackgroundScanner::status() {
    std::lock_guard<std::mutex> lock(mu_);
    return status_;
}

void BackgroundScanner::run() {
    while (!stop_) {
        if (rescan_) {
            rescan_ = false;
            busy_ = true;
            for (auto& root : roots_) {
                std::string st;
                {
                    std::lock_guard<std::mutex> lock(mu_);
                    status_ = "Indexing " + basename_of(root);
                }
                // The scanner writes progress into `st`; copy it out as it goes.
                std::atomic<bool> done{false};
                std::thread mirror([&] {
                    while (!done && !stop_) {
                        std::this_thread::sleep_for(std::chrono::milliseconds(250));
                        std::lock_guard<std::mutex> lock(mu_);
                        if (!st.empty()) status_ = st;
                    }
                });
                scanner_.scan(root, stop_, &st);
                done = true;
                mirror.join();
            }
            {
                std::lock_guard<std::mutex> lock(mu_);
                status_.clear();
            }
            busy_ = false;
        }
        for (int i = 0; i < 10 && !stop_ && !rescan_; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
}

// ---- browsing ----------------------------------------------------------

const char* sort_label(Sort s) {
    switch (s) {
        case Sort::AZ: return "A-Z";
        case Sort::ZA: return "Z-A";
        case Sort::Recent: return "Recent";
        case Sort::Least: return "Least recent";
    }
    return "";
}

Sort next_sort(Sort s) { return static_cast<Sort>((static_cast<int>(s) + 1) % 4); }

// Numbers compare by value ("track2" before "track10"), letters ignore case.
bool natural_less(const std::string& a, const std::string& b) {
    size_t i = 0, j = 0;
    while (i < a.size() && j < b.size()) {
        unsigned char ca = static_cast<unsigned char>(a[i]), cb = static_cast<unsigned char>(b[j]);
        if (isdigit(ca) && isdigit(cb)) {
            size_t ie = i, je = j;
            while (ie < a.size() && isdigit(static_cast<unsigned char>(a[ie]))) ++ie;
            while (je < b.size() && isdigit(static_cast<unsigned char>(b[je]))) ++je;
            std::string na = a.substr(i, ie - i), nb = b.substr(j, je - j);
            na.erase(0, std::min(na.find_first_not_of('0'), na.size() - 1));
            nb.erase(0, std::min(nb.find_first_not_of('0'), nb.size() - 1));
            if (na.size() != nb.size()) return na.size() < nb.size();
            if (na != nb) return na < nb;
            i = ie;
            j = je;
        } else {
            int la = tolower(ca), lb = tolower(cb);
            if (la != lb) return la < lb;
            ++i;
            ++j;
        }
    }
    return a.size() - i < b.size() - j;
}

std::vector<Item> list_roots(const std::vector<std::string>& roots) {
    std::vector<Item> out;
    for (auto& r : roots) {
        if (!is_dir(r)) continue;
        Item it;
        it.kind = ItemKind::Root;
        it.path = r;
        it.name = r;
        out.push_back(it);
    }
    return out;
}

std::vector<Item> list_folder(const std::string& folder, Database& db, Sort sort) {
    std::vector<Item> dirs, files;
    auto stats = db.folder_stats(folder);
    for (auto& e : read_dir(folder)) {
        Item it;
        it.path = e.path;
        it.name = e.name;
        if (e.dir) {
            it.kind = ItemKind::Dir;
            dirs.push_back(it);
        } else if (is_playable(e.path)) {
            it.kind = ItemKind::File;
            it.label = label_for(e.path);
            auto s = stats.find(e.path);
            if (s != stats.end()) {
                it.subsong_count = s->second.subsong_count;
                it.last_played = s->second.last_played;
                it.rating = s->second.rating;
            }
            files.push_back(it);
        }
    }
    auto by_name = [&](const Item& a, const Item& b) {
        return sort == Sort::ZA ? natural_less(b.name, a.name) : natural_less(a.name, b.name);
    };
    std::sort(dirs.begin(), dirs.end(), by_name);
    std::sort(files.begin(), files.end(), by_name);
    if (sort == Sort::Recent)  // most recently played first; never played after, A-Z
        std::stable_sort(files.begin(), files.end(), [](const Item& a, const Item& b) { return a.last_played > b.last_played; });
    else if (sort == Sort::Least)  // never played first, then the longest ago
        std::stable_sort(files.begin(), files.end(), [](const Item& a, const Item& b) { return a.last_played < b.last_played; });
    dirs.insert(dirs.end(), files.begin(), files.end());
    return dirs;
}

std::vector<Item> subsong_items(const Item& file, Database& db) {
    std::vector<Item> out;
    for (auto& r : db.subsongs_for_path(file.path)) {
        Item it;
        it.kind = ItemKind::Subsong;
        it.path = file.path;
        it.name = r.title.empty() ? "Subsong " + std::to_string(r.subsong + 1) : r.title;
        it.label = file.label;
        it.subsong = r.subsong;
        it.last_played = r.last_played;
        it.rating = r.rating;
        it.duration = r.duration;
        out.push_back(it);
    }
    return out;
}

std::vector<std::string> files_under(const std::string& folder) {
    std::vector<std::string> files;
    walk(folder, 0, files);
    return files;
}

// ---- random play -------------------------------------------------------

std::vector<Entry> collect_entries(const std::string& folder, Database& db) {
    std::vector<Entry> out;
    std::string cur_dir;
    std::map<std::string, FileStats> stats;
    for (auto& f : files_under(folder)) {
        std::string d = dir_of(f);
        if (d != cur_dir) {
            cur_dir = d;
            stats = db.folder_stats(d);
        }
        auto s = stats.find(f);
        int count = s == stats.end() ? 1 : std::max(1, s->second.subsong_count);
        for (int i = 0; i < count; ++i) out.push_back({f, i});
    }
    return out;
}

Shuffler::Shuffler(Database& db, const std::string& folder, std::vector<Entry> entries)
    : db_(db), scope_(folder), entries_(std::move(entries)), rng_(std::random_device{}()) {}

bool Shuffler::next(Entry& out) {
    if (entries_.empty()) return false;
    auto played = db_.shuffle_played(scope_);
    std::vector<const Entry*> pool;
    for (auto& e : entries_)
        if (!played.count(e)) pool.push_back(&e);
    if (pool.empty()) {
        // Everything has played: start a new round, but never with the tune just heard.
        db_.shuffle_reset(scope_);
        for (auto& e : entries_)
            if (!has_last_ || e != last_) pool.push_back(&e);
        if (pool.empty())
            for (auto& e : entries_) pool.push_back(&e);
    }
    std::uniform_int_distribution<size_t> pick(0, pool.size() - 1);
    out = *pool[pick(rng_)];
    db_.shuffle_mark(scope_, out.first, out.second);
    last_ = out;
    has_last_ = true;
    return true;
}

}  // namespace tp
