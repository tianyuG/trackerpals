#include "audio_out.h"

#include <SDL2/SDL.h>
#include <time.h>

#include <cstdio>
#include <cstdlib>

#include <algorithm>
#include <vector>


namespace tp {

namespace {

double now_s() {
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}

// Wraps the caller's fill function and keeps the load and lateness numbers.
struct Meter {
    FillFn fill;
    AudioStats* stats = nullptr;
    int rate = 48000;
    double last = 0;
    double smoothed = 0;

    void run(int16_t* out, int frames) {
        double t0 = now_s();
        double budget = static_cast<double>(frames) / rate;
        if (last > 0 && t0 - last > budget * 1.5) stats->late++;
        last = t0;
        fill(out, frames);
        double pct = (now_s() - t0) / budget * 100.0;
        smoothed = smoothed * 0.9 + pct * 0.1;
        stats->load_pct = static_cast<int>(smoothed + 0.5);
        if (pct > stats->peak_load_pct) stats->peak_load_pct = static_cast<int>(pct + 0.5);
        stats->frames += frames;
    }
};

class SdlAudio : public AudioOut {
public:
    const char* name() const override { return "SDL"; }

    bool start(int rate, int block, FillFn fill, std::string& err) override {
        stop();
        stats.reset();
        meter_ = Meter{std::move(fill), &stats, rate};
        if (!SDL_WasInit(SDL_INIT_AUDIO) && SDL_InitSubSystem(SDL_INIT_AUDIO) < 0) {
            err = SDL_GetError();
            return false;
        }
        SDL_AudioSpec want = {};
        SDL_AudioSpec got = {};
        want.freq = rate;
        want.format = AUDIO_S16SYS;
        want.channels = 2;
        want.samples = static_cast<Uint16>(block);
        want.callback = &SdlAudio::callback;
        want.userdata = this;
        // No changes allowed: SDL converts if the output (a Bluetooth headset,
        // say) runs at another rate.
        dev_ = SDL_OpenAudioDevice(nullptr, 0, &want, &got, 0);
        if (!dev_) {
            err = SDL_GetError();
            return false;
        }
        const char* where = getenv("AUDIODEV");
        fprintf(stderr, "audio: %s, device %s, %d Hz, %d frames\n", SDL_GetCurrentAudioDriver(),
                where ? where : "default", got.freq, got.samples);
        open_ = true;
        SDL_PauseAudioDevice(dev_, 0);
        return true;
    }

    void stop() override {
        if (open_) {
            SDL_CloseAudioDevice(dev_);
            open_ = false;
        }
    }

    ~SdlAudio() override { stop(); }

private:
    static void callback(void* user, Uint8* stream, int len) {
        auto* self = static_cast<SdlAudio*>(user);
        self->meter_.run(reinterpret_cast<int16_t*>(stream), len / 4);
    }

    Meter meter_;
    SDL_AudioDeviceID dev_ = 0;
    bool open_ = false;
};

}  // namespace

AudioOut* make_sdl_audio() { return new SdlAudio(); }

}  // namespace tp
