#pragma once
// Video capture: what the screen shows and the music as it plays, written as
// an AVI file with JPEG frames and 16-bit stereo sound. Frames are encoded on
// a worker thread; when it falls behind, a frame is left out and the one
// before stays on screen a little longer, so picture and sound stay together.

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace tp {

class Recorder {
public:
    ~Recorder() { stop(); }

    // `audio_delay`: how far the sound being made runs ahead of what is heard
    // and shown, in seconds.
    bool start(const std::string& path, int w, int h, int fps, int rate, double audio_delay, std::string& err);
    // Returns the reason it stopped by itself (file full, card full), if any.
    std::string stop();
    bool active() const { return active_; }
    double seconds() const;
    const std::string& path() const { return path_; }
    // Why it stopped by itself, once; empty while all is well.
    std::string take_problem();

    // A frame as 32-bit pixels: XRGB in memory order B, G, R, X (SDL's RGB888
    // on little endian), rows top first. `bottom_up` for OpenGL's RGBA rows.
    void frame_xrgb(const void* pixels, int pitch, int w, int h);
    void frame_rgba_bottom_up(const void* pixels, int w, int h);
    // Called from the audio thread with what was just made.
    void audio(const int16_t* samples, int frames);
    bool wants_frame() const;

private:
    struct Frame {
        int index = 0;
        int w = 0, h = 0;
        bool rgba_bottom_up = false;
        std::vector<uint8_t> px;  // 4 bytes a pixel
    };
    struct IndexEntry {
        char id[4];
        uint32_t flags, offset, size;
    };

    void run();
    void write_header();
    void finish();
    void chunk(const char* id, const void* data, uint32_t size, bool key);
    void write_audio(bool all);
    void submit(Frame&& f);
    int frame_index_now() const;

    FILE* f_ = nullptr;
    std::string path_, problem_;
    int w_ = 0, h_ = 0, fps_ = 30, rate_ = 48000;
    double t0_ = 0;
    std::atomic<bool> active_{false};
    std::atomic<bool> full_{false};

    std::thread worker_;
    std::mutex mu_;
    std::condition_variable cv_;
    std::deque<Frame> frames_;
    bool quit_ = false;
    int last_index_ = -1;     // the last frame index handed to the worker

    std::mutex audio_mu_;
    std::vector<int16_t> audio_;  // made but not yet written
    int64_t audio_frames_ = 0;    // all handed over, silence filled in included

    // Written by the worker only.
    int written_frames_ = 0;   // video frames in the file, repeats included
    int64_t written_audio_ = 0;
    uint32_t movi_start_ = 0;
    uint32_t biggest_ = 0;
    std::vector<IndexEntry> index_;
    std::vector<uint8_t> jpeg_;
    std::vector<uint8_t> rgb_;
};

}  // namespace tp
