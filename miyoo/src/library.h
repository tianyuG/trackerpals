// The music library: indexing files into the database, listing folders for
// the browser, and random play with no repeats. Ports of trackerpals/library
// and trackerpals/ui/browser_model.py.
#pragma once

#include <atomic>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "db.h"

namespace tp {

class Scanner {
public:
    explicit Scanner(Database& db) : db_(db) {}
    // Makes sure a file is in the database. Returns its track id, 0 if unplayable.
    long index_file(const std::string& path, const std::string& root = "");
    // Indexes everything under root and forgets files that are gone.
    int scan(const std::string& root, const std::atomic<bool>& stop, std::string* status);

private:
    Database& db_;
};

// Scans every library root once at start (and again on request) in a thread.
class BackgroundScanner {
public:
    BackgroundScanner(Scanner& scanner, std::vector<std::string> roots);
    ~BackgroundScanner();
    void start();
    void request_rescan();
    std::string status();  // "" when idle
    bool busy() const { return busy_ || rescan_; }

private:
    void run();
    Scanner& scanner_;
    std::vector<std::string> roots_;
    std::thread thread_;
    std::atomic<bool> stop_{false}, rescan_{true}, busy_{false};
    std::mutex mu_;
    std::string status_;
};

enum class ItemKind { Root, Dir, File, Subsong };

struct Item {
    ItemKind kind = ItemKind::File;
    std::string path;
    std::string name;
    std::string label;  // format chip
    int subsong = -1;   // for Subsong items
    int subsong_count = 1;
    double last_played = 0;
    int rating = 0;
    double duration = 0;
    bool expanded = false;
    // Identity for selection: whole file or folder, or one subsong.
    std::pair<std::string, int> key() const { return {path, subsong}; }
};

enum class Sort { AZ, ZA, Recent, Least };
const char* sort_label(Sort s);
Sort next_sort(Sort s);

bool natural_less(const std::string& a, const std::string& b);
std::vector<Item> list_roots(const std::vector<std::string>& roots);
std::vector<Item> list_folder(const std::string& folder, Database& db, Sort sort);
std::vector<Item> subsong_items(const Item& file, Database& db);
// Every playable file under a folder (recursively), sorted.
std::vector<std::string> files_under(const std::string& folder);

using Entry = std::pair<std::string, int>;  // (path, subsong)

// Every playable (file, subsong) under a folder. Unindexed files count once.
std::vector<Entry> collect_entries(const std::string& folder, Database& db);

class Shuffler {
public:
    Shuffler(Database& db, const std::string& folder, std::vector<Entry> entries);
    bool next(Entry& out);
    const std::string& folder() const { return scope_; }
    size_t size() const { return entries_.size(); }

private:
    Database& db_;
    std::string scope_;
    std::vector<Entry> entries_;
    std::mt19937 rng_;
    Entry last_;
    bool has_last_ = false;
};

}  // namespace tp
