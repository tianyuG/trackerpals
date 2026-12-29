// Audio output through SDL2, with the load and lateness numbers Settings shows.
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>

namespace tp {

using FillFn = std::function<void(int16_t* out, int frames)>;

struct AudioStats {
    std::atomic<int> load_pct{0};       // render time / buffer duration, smoothed
    std::atomic<int> peak_load_pct{0};  // worst single buffer since start
    std::atomic<int> late{0};           // buffers that arrived noticeably late
    std::atomic<long> frames{0};        // frames handed to the device
    void reset() { load_pct = 0; peak_load_pct = 0; late = 0; frames = 0; }
};

class AudioOut {
public:
    virtual ~AudioOut() = default;
    virtual const char* name() const = 0;
    // Starts pulling audio from `fill` at `rate` Hz, `block` frames at a time.
    virtual bool start(int rate, int block, FillFn fill, std::string& err) = 0;
    virtual void stop() = 0;
    AudioStats stats;
};

AudioOut* make_sdl_audio();

}  // namespace tp
