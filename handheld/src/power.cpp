#include "power.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace tp {

namespace {
// launch.sh puts the speeds back from this file if the app crashes.
const char* const kRestoreFile = "/tmp/trackerpals-power";
const long kScreenKhz = 1200000;  // for the pattern view: about two thirds of the top speed

std::string read_line(const std::string& path) {
    std::ifstream f(path);
    std::string s;
    std::getline(f, s);
    while (!s.empty() && isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    return s;
}
}  // namespace

PowerControl::PowerControl() {
    const char* env = getenv("TP_SYSFS");  // for tests
#ifndef TP_TRIMUI
    if (!env) return;  // leave a desktop alone
#endif
    std::string root = env ? env : "/sys";
    add(true, root + "/devices/system/cpu/cpu0/cpufreq", "scaling_", "scaling_available_frequencies");
    std::string devfreq = root + "/class/devfreq";
    if (DIR* d = opendir(devfreq.c_str())) {
        std::string others;
        while (dirent* e = readdir(d)) {
            if (strstr(e->d_name, "gpu")) add(false, devfreq + "/" + e->d_name, "", "available_frequencies");
            else if (e->d_name[0] != '.') others += std::string(" ") + e->d_name;
        }
        closedir(d);
        if (!others.empty()) fprintf(stderr, "power: also in %s:%s\n", devfreq.c_str(), others.c_str());
    } else {
        fprintf(stderr, "power: no %s, so the GPU speed can't be read or set there\n", devfreq.c_str());
    }
    thermal_ = root + "/class/thermal";
}

void PowerControl::add(bool cpu, const std::string& dir, const char* prefix, const char* steps_file) {
    Unit u;
    u.cpu = cpu;
    u.dir = dir;
    u.min_file = dir + "/" + prefix + "min_freq";
    u.current_file = dir + "/" + prefix + "cur_freq";
    u.normal = read_line(u.min_file);
    std::string max = read_line(dir + "/" + prefix + "max_freq");
    u.top = atol(max.c_str());
    std::stringstream ss(read_line(dir + "/" + steps_file));
    for (long f; ss >> f;)
        if (f <= u.top) u.steps.push_back(f);  // never above what the firmware allows
    std::sort(u.steps.begin(), u.steps.end());
    std::string governor = read_line(dir + "/" + (cpu ? "scaling_governor" : "governor"));
    fprintf(stderr, "power: %s, %s, lowest %s, highest %s, steps:", dir.c_str(), governor.empty() ? "no governor" : governor.c_str(),
            u.normal.empty() ? "?" : u.normal.c_str(), max.empty() ? "?" : max.c_str());
    for (long f : u.steps) fprintf(stderr, " %ld", f);
    fprintf(stderr, "\n");
    if (atol(u.normal.c_str()) > 0 && !u.steps.empty()) units_.push_back(u);
}

bool PowerControl::write(const std::string& path, const std::string& value) {
    int fd = open(path.c_str(), O_WRONLY | O_TRUNC | O_CLOEXEC);
    if (fd < 0) return false;
    bool ok = ::write(fd, value.data(), value.size()) == static_cast<ssize_t>(value.size());
    int e = errno;
    close(fd);
    errno = e;
    return ok;
}

void PowerControl::set(Power p) {
    if (p == now_ || units_.empty()) return;
    if (now_ == Power::Low) {
        std::ofstream f(kRestoreFile);
        for (auto& u : units_) f << u.normal << " " << u.min_file << "\n";
    }
    for (size_t i = 0; i < units_.size();) {
        Unit& u = units_[i];
        long normal = atol(u.normal.c_str()), want = normal;
        if (p == Power::Full) {
            want = u.steps.back();
        } else if (p == Power::Screen && u.cpu) {
            auto it = std::lower_bound(u.steps.begin(), u.steps.end(), kScreenKhz);
            want = it == u.steps.end() ? u.steps.back() : *it;
        }
        want = std::max(want, normal);
        if (!write(u.min_file, want == normal ? u.normal : std::to_string(want))) {
            fprintf(stderr, "power: can't set %s to %ld: %s\n", u.min_file.c_str(), want, strerror(errno));
            write(u.min_file, u.normal);
            units_.erase(units_.begin() + static_cast<long>(i));
            continue;
        }
        ++i;
    }
    now_ = p;
    if (p == Power::Low) unlink(kRestoreFile);
}

std::string PowerControl::speeds() const {
    std::string out;
    for (auto& u : units_) {
        long f = atol(read_line(u.current_file).c_str());
        if (!out.empty()) out += ", ";
        out += (u.cpu ? "cpu " : "gpu ") + std::to_string(f / (u.cpu ? 1000 : 1000000)) + " MHz";
    }
    // The hottest sensor: a hot device slows itself down.
    long hottest = 0;
    for (int i = 0; !thermal_.empty() && i < 8; ++i)
        hottest = std::max(hottest, atol(read_line(thermal_ + "/thermal_zone" + std::to_string(i) + "/temp").c_str()));
    if (hottest > 0) out += (out.empty() ? "" : ", ") + std::to_string(hottest > 1000 ? hottest / 1000 : hottest) + " C";
    return out;
}

}  // namespace tp
