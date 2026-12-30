// Asks the system for more CPU and GPU speed while the picture has to move.
//
// The firmware picks the CPU speed from how busy it has been, so it starts out
// slow and an animation stutters until it catches up. This raises the lowest
// speed it may pick, and puts the old value back when the need is over.
#pragma once

#include <string>
#include <vector>

namespace tp {

enum class Power { Low, Screen, Full };  // music only; the pattern view; the visualizer

class PowerControl {
public:
    PowerControl();
    ~PowerControl() { set(Power::Low); }
    void set(Power p);
    // "cpu 1608 MHz, gpu 624 MHz, 61 C", for the log.
    std::string speeds() const;

private:
    struct Unit {
        bool cpu = false;
        std::string dir, min_file, current_file;
        std::string normal;       // the lowest speed as it was
        std::vector<long> steps;  // rising; Hz for a GPU, kHz for the CPU
        long top = 0;
    };
    void add(bool cpu, const std::string& dir, const char* prefix, const char* steps_file);
    static bool write(const std::string& path, const std::string& value);

    std::vector<Unit> units_;
    std::string thermal_;  // folder of temperature sensors
    Power now_ = Power::Low;
};

}  // namespace tp
