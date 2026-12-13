#include "vfs.h"

#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cctype>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <set>

#include "miniz/tp_rename.h"  // our miniz, renamed apart from libopenmpt's
#include "miniz/miniz.h"

namespace tp {

namespace {

struct Member {
    unsigned index = 0;
    long size = 0;
    double mtime = 0;
};

struct ZipIndex {
    long size = 0;
    double mtime = 0;
    std::map<std::string, Member> files;  // inner path -> member
    std::set<std::string> dirs;           // inner folder paths
};

std::mutex g_mu;
std::list<std::pair<std::string, std::shared_ptr<ZipIndex>>> g_indexes;  // most recent first
const size_t kMaxIndexes = 4;
std::string g_temp;
std::deque<std::string> g_extracted;  // oldest first
const size_t kMaxExtracted = 6;

bool stat_path(const std::string& p, struct stat& st) { return stat(p.c_str(), &st) == 0; }

bool ends_with_zip(const std::string& s, size_t end) {
    if (end < 4) return false;
    return s[end - 4] == '.' && tolower(static_cast<unsigned char>(s[end - 3])) == 'z' &&
           tolower(static_cast<unsigned char>(s[end - 2])) == 'i' &&
           tolower(static_cast<unsigned char>(s[end - 1])) == 'p';
}

bool mentions_zip(const std::string& path) {
    for (size_t i = 0; i + 4 <= path.size(); ++i)
        if (ends_with_zip(path, i + 4)) return true;
    return false;
}

// Splits "/a/b.zip/c/d.mod" into ("/a/b.zip", "c/d.mod"). The zip itself
// gives inner "". False when no component of the path is a zip file.
bool split_zip(const std::string& path, std::string& zip, std::string& inner) {
    if (!mentions_zip(path)) return false;
    for (size_t i = 1; i <= path.size(); ++i) {
        if (i != path.size() && path[i] != '/') continue;
        if (!ends_with_zip(path, i)) continue;
        std::string prefix = path.substr(0, i);
        struct stat st;
        if (stat_path(prefix, st) && S_ISREG(st.st_mode)) {
            zip = prefix;
            inner = i < path.size() ? path.substr(i + 1) : "";
            while (!inner.empty() && inner.back() == '/') inner.pop_back();
            return true;
        }
    }
    return false;
}

std::shared_ptr<ZipIndex> load_index(const std::string& zip) {
    struct stat st;
    if (!stat_path(zip, st)) return nullptr;
    long size = static_cast<long>(st.st_size);
    double mtime = static_cast<double>(st.st_mtime);
    std::lock_guard<std::mutex> lock(g_mu);
    for (auto it = g_indexes.begin(); it != g_indexes.end(); ++it) {
        if (it->first != zip) continue;
        if (it->second->size == size && it->second->mtime == mtime) {
            g_indexes.splice(g_indexes.begin(), g_indexes, it);
            return g_indexes.front().second;
        }
        g_indexes.erase(it);
        break;
    }
    mz_zip_archive za;
    std::memset(&za, 0, sizeof za);
    if (!mz_zip_reader_init_file(&za, zip.c_str(), 0)) return nullptr;
    auto idx = std::make_shared<ZipIndex>();
    idx->size = size;
    idx->mtime = mtime;
    unsigned n = mz_zip_reader_get_num_files(&za);
    for (unsigned i = 0; i < n; ++i) {
        mz_zip_archive_file_stat fs;
        if (!mz_zip_reader_file_stat(&za, i, &fs)) continue;
        std::string name = fs.m_filename;
        for (auto& c : name)
            if (c == '\\') c = '/';
        while (!name.empty() && name.front() == '/') name.erase(0, 1);
        if (name.empty() || name.compare(0, 9, "__MACOSX/") == 0) continue;
        bool is_dir = fs.m_is_directory || name.back() == '/';
        while (!name.empty() && name.back() == '/') name.pop_back();
        if (name.empty()) continue;
        if (is_dir) {
            idx->dirs.insert(name);
        } else if (fs.m_is_supported && !fs.m_is_encrypted) {
            Member m;
            m.index = i;
            m.size = static_cast<long>(fs.m_uncomp_size);
            m.mtime = static_cast<double>(fs.m_time);
            idx->files[name] = m;
        }
        // Every parent counts as a folder, even without its own entry.
        for (size_t s = name.find('/'); s != std::string::npos; s = name.find('/', s + 1))
            idx->dirs.insert(name.substr(0, s));
    }
    mz_zip_reader_end(&za);
    g_indexes.emplace_front(zip, idx);
    if (g_indexes.size() > kMaxIndexes) g_indexes.pop_back();
    return idx;
}

// The part of `inner` directly below `folder` ("" = top), or "" if it isn't.
std::string child_of(const std::string& folder, const std::string& inner) {
    if (folder.empty()) return inner.find('/') == std::string::npos ? inner : "";
    if (inner.size() <= folder.size() + 1 || inner.compare(0, folder.size(), folder) != 0 || inner[folder.size()] != '/')
        return "";
    std::string rest = inner.substr(folder.size() + 1);
    return rest.find('/') == std::string::npos ? rest : "";
}

std::string temp_dir() {
    if (!g_temp.empty()) return g_temp;
    const char* env = getenv("TP_TMP");
    g_temp = env && *env ? env : "/tmp/trackerpals";
    return g_temp;
}

std::string hex64(unsigned long long v) {
    char buf[17];
    snprintf(buf, sizeof buf, "%016llx", v);
    return buf;
}

unsigned long long fnv1a(const std::string& s) {
    unsigned long long h = 1469598103934665603ULL;
    for (unsigned char c : s) {
        h ^= c;
        h *= 1099511628211ULL;
    }
    return h;
}

void forget_extracted(const std::string& file) {
    unlink(file.c_str());
    size_t slash = file.find_last_of('/');
    if (slash != std::string::npos) rmdir(file.substr(0, slash).c_str());
}

}  // namespace

void vfs_set_temp_dir(const std::string& dir) {
    std::lock_guard<std::mutex> lock(g_mu);
    g_temp = dir;
}

bool vfs_in_zip(const std::string& path) {
    std::string zip, inner;
    return split_zip(path, zip, inner) && !inner.empty();
}

std::vector<VfsEntry> vfs_list(const std::string& folder) {
    std::vector<VfsEntry> out;
    std::string zip, inner;
    if (split_zip(folder, zip, inner)) {
        auto idx = load_index(zip);
        if (!idx) return out;
        for (auto& d : idx->dirs) {
            std::string c = child_of(inner, d);
            if (c.empty() || c[0] == '.') continue;
            VfsEntry e;
            e.name = c;
            e.dir = true;
            out.push_back(e);
        }
        for (auto& f : idx->files) {
            std::string c = child_of(inner, f.first);
            if (c.empty() || c[0] == '.') continue;
            VfsEntry e;
            e.name = c;
            e.size = f.second.size;
            e.mtime = f.second.mtime;
            // A zip inside a zip stays a plain file; it is not opened.
            out.push_back(e);
        }
        return out;
    }
    DIR* d = opendir(folder.c_str());
    if (!d) return out;
    while (dirent* de = readdir(d)) {
        if (de->d_name[0] == '.') continue;
        std::string p = folder + "/" + de->d_name;
        struct stat st;
        if (!stat_path(p, st)) continue;
        VfsEntry e;
        e.name = de->d_name;
        if (S_ISDIR(st.st_mode)) {
            e.dir = true;
        } else if (S_ISREG(st.st_mode)) {
            e.size = static_cast<long>(st.st_size);
            e.mtime = static_cast<double>(st.st_mtime);
            if (ends_with_zip(e.name, e.name.size())) e.dir = e.zip = true;
        } else {
            continue;
        }
        out.push_back(e);
    }
    closedir(d);
    return out;
}

bool vfs_is_dir(const std::string& path) {
    std::string zip, inner;
    if (split_zip(path, zip, inner)) {
        if (inner.empty()) return true;
        auto idx = load_index(zip);
        return idx && idx->dirs.count(inner);
    }
    struct stat st;
    return stat_path(path, st) && S_ISDIR(st.st_mode);
}

bool vfs_stat(const std::string& path, long& size, double& mtime) {
    std::string zip, inner;
    if (split_zip(path, zip, inner)) {
        if (inner.empty()) return false;
        auto idx = load_index(zip);
        if (!idx) return false;
        auto it = idx->files.find(inner);
        if (it == idx->files.end()) return false;
        size = it->second.size;
        mtime = it->second.mtime;
        return true;
    }
    struct stat st;
    if (!stat_path(path, st) || !S_ISREG(st.st_mode)) return false;
    size = static_cast<long>(st.st_size);
    mtime = static_cast<double>(st.st_mtime);
    return true;
}

bool vfs_exists(const std::string& path) {
    long size;
    double mtime;
    return vfs_stat(path, size, mtime) || vfs_is_dir(path);
}

std::string vfs_local(const std::string& path, std::string* err) {
    std::string zip, inner;
    if (!split_zip(path, zip, inner)) return path;
    auto idx = load_index(zip);
    if (!idx || !idx->files.count(inner)) {
        if (err) *err = "not found in the zip";
        return "";
    }
    auto it = idx->files.find(inner);
    std::lock_guard<std::mutex> lock(g_mu);
    std::string base = inner.substr(inner.find_last_of('/') + 1);
    std::string dir = temp_dir() + "/" + hex64(fnv1a(path) ^ static_cast<unsigned long long>(idx->mtime));
    std::string out = dir + "/" + base;
    for (auto e = g_extracted.begin(); e != g_extracted.end(); ++e)
        if (*e == out) {
            g_extracted.erase(e);
            g_extracted.push_back(out);
            return out;
        }
    mkdir(temp_dir().c_str(), 0755);
    mkdir(dir.c_str(), 0755);
    mz_zip_archive za;
    std::memset(&za, 0, sizeof za);
    bool ok = mz_zip_reader_init_file(&za, zip.c_str(), 0) &&
              mz_zip_reader_extract_to_file(&za, it->second.index, out.c_str(), 0);
    if (!ok && err) *err = std::string("cannot extract: ") + mz_zip_get_error_string(mz_zip_get_last_error(&za));
    mz_zip_reader_end(&za);
    if (!ok) {
        forget_extracted(out);
        return "";
    }
    g_extracted.push_back(out);
    while (g_extracted.size() > kMaxExtracted) {
        forget_extracted(g_extracted.front());
        g_extracted.pop_front();
    }
    return out;
}

}  // namespace tp
