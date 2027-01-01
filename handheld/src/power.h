// Asks the system for more CPU and GPU speed while the picture has to move.
//
// The firmware picks the CPU speed from how busy it has been, so it starts out
// slow and an animation stutters until it catches up. This raises the lowest
// speed it may pick, and puts the old value back when the need is over. The
// firmware can change the limits meanwhile, so they are checked every second.
#pragma once

#include <string>
#include <vector>

namespace tp {

enum class Power { Low, Screen, Full };  // music only; the pattern view; the visualizer

class PowerControl {
public:
    PowerControl();
    ~PowerControl() { set(Power::Low); }
    void set(Power p);  // call it often: that is when the limits are checked
    int cpu_mhz() const;  // now; 0 when unknown
    // "cpu 1608 MHz, gpu 624 MHz, 61 C", for the log.
    std::string speeds() const;

private:
    struct Unit {
        bool cpu = false;
        std::string min_file, max_file, current_file;
        long normal_min = 0, normal_max = 0;  // the limits as they were
        std::vector<long> steps;              // rising; Hz for a GPU, kHz for the CPU
        int failures = 0;
    };
    void add(bool cpu, const std::string& dir, const char* prefix, const char* steps_file);
    bool apply(Unit& u, Power p);  // true if the limits had to be changed
    static bool write(const std::string& path, long value);

    std::vector<Unit> units_;
    std::string thermal_;  // folder of temperature sensors
    Power now_ = Power::Low;
    double checked_ = 0;
    int changed_ = 0;  // times something else had moved the limits
};

}  // namespace tp
