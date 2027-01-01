#include "power.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <time.h>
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

long read_number(const std::string& path) { return atol(read_line(path).c_str()); }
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
    u.min_file = dir + "/" + prefix + "min_freq";
    u.max_file = dir + "/" + prefix + "max_freq";
    u.current_file = dir + "/" + prefix + "cur_freq";
    u.normal_min = read_number(u.min_file);
    u.normal_max = read_number(u.max_file);
    // What the chip is rated for. The highest allowed now may be lower.
    long top = std::max(u.normal_max, cpu ? read_number(dir + "/cpuinfo_max_freq") : 0);
    std::stringstream ss(read_line(dir + "/" + steps_file));
    for (long f; ss >> f;)
        if (f <= top) u.steps.push_back(f);
    std::sort(u.steps.begin(), u.steps.end());
    std::string governor = read_line(dir + "/" + (cpu ? "scaling_governor" : "governor"));
    fprintf(stderr, "power: %s, %s, lowest %ld, highest %ld, rated %ld, steps:", dir.c_str(),
            governor.empty() ? "no governor" : governor.c_str(), u.normal_min, u.normal_max, top);
    for (long f : u.steps) fprintf(stderr, " %ld", f);
    fprintf(stderr, "\n");
    if (u.normal_min > 0 && u.normal_max > 0 && !u.steps.empty()) units_.push_back(u);
}

bool PowerControl::write(const std::string& path, long value) {
    std::string text = std::to_string(value);
    int fd = open(path.c_str(), O_WRONLY | O_TRUNC | O_CLOEXEC);
    if (fd < 0) return false;
    bool ok = ::write(fd, text.data(), text.size()) == static_cast<ssize_t>(text.size());
    int e = errno;
    close(fd);
    errno = e;
    return ok;
}

bool PowerControl::apply(Unit& u, Power p) {
    long low = u.normal_min, high = u.normal_max;
    if (p == Power::Full) {
        low = high = u.steps.back();
    } else if (p == Power::Screen && u.cpu) {
        auto it = std::lower_bound(u.steps.begin(), u.steps.end(), kScreenKhz);
        low = std::max(low, std::min(high, it == u.steps.end() ? u.steps.back() : *it));
    }
    long min_now = read_number(u.min_file), max_now = read_number(u.max_file);
    if (min_now == low && max_now == high) return false;
    // The lowest may never be above the highest, not even between the two.
    bool ok = true;
    if (max_now < high) ok = write(u.max_file, high);
    if (min_now != low) ok = write(u.min_file, low) && ok;
    if (max_now > high) ok = write(u.max_file, high) && ok;
    if (!ok && u.failures++ == 0) fprintf(stderr, "power: can't set %s to %ld: %s\n", u.min_file.c_str(), low, strerror(errno));
    return true;
}

void PowerControl::set(Power p) {
    if (units_.empty()) return;
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    double now = static_cast<double>(t.tv_sec) + static_cast<double>(t.tv_nsec) / 1e9;
    if (p == now_) {
        if (p == Power::Low || now - checked_ < 1) return;
        checked_ = now;
        for (auto& u : units_) {
            long min_now = read_number(u.min_file), max_now = read_number(u.max_file);
            if (u.failures < 5 && apply(u, p) && changed_++ < 5)
                fprintf(stderr, "power: the %s limits were changed to %ld to %ld; set again\n", u.cpu ? "cpu" : "gpu", min_now, max_now);
        }
        return;
    }
    if (now_ == Power::Low) {
        std::ofstream f(kRestoreFile);
        for (auto& u : units_) f << u.normal_min << " " << u.min_file << "\n" << u.normal_max << " " << u.max_file << "\n";
    }
    for (auto& u : units_) apply(u, p);
    now_ = p;
    checked_ = now;
    if (p == Power::Low) unlink(kRestoreFile);
}

int PowerControl::cpu_mhz() const {
    for (auto& u : units_)
        if (u.cpu) return static_cast<int>(read_number(u.current_file) / 1000);
    return 0;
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
