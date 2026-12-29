// A thin file-system layer that treats zip files as folders.
//
// A path such as /Music/Amiga/collection.zip/Purple Motion/fishy.mod names a
// file inside a zip. Browsing, scanning and the database use these paths as
// they are; playback asks local_path() for a real file, which extracts the
// member to a temporary folder. Zips inside zips are not opened.
#pragma once

#include <string>
#include <vector>

namespace tp {

struct VfsEntry {
    std::string name;  // file or folder name, as stored
    bool dir = false;
    bool zip = false;  // a zip file, listed as a folder
    long size = 0;
    double mtime = 0;
};

// The folder's entries, unsorted. Works for real folders, zips and folders
// inside zips. Hidden names (starting with '.') are skipped.
std::vector<VfsEntry> vfs_list(const std::string& folder);

bool vfs_is_dir(const std::string& path);  // a folder, a zip, or a folder inside a zip
bool vfs_stat(const std::string& path, long& size, double& mtime);  // files only
bool vfs_exists(const std::string& path);
bool vfs_in_zip(const std::string& path);

// A real file for `path`: the path itself for ordinary files, or a copy
// extracted to the temporary folder for zip members. Empty on failure.
// A few recent extractions are kept and older ones deleted.
std::string vfs_local(const std::string& path, std::string* err = nullptr);

// Where zip members are extracted (default /tmp/trackerpals, or $TP_TMP).
void vfs_set_temp_dir(const std::string& dir);

}  // namespace tp
