#include "audio_out.h"

#ifdef TP_SDL2
#include <SDL2/SDL.h>
#else
#include <SDL/SDL.h>
#endif
#include <pthread.h>
#include <time.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>

#include <algorithm>
#include <vector>

#ifdef TP_HAVE_MIAO
#include <mi_ao.h>
#include <mi_sys.h>
#endif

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

// ---- SDL -----------------------------------------------------------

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
#ifdef TP_SDL2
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
#else
        if (SDL_OpenAudio(&want, &got) < 0) {
            err = SDL_GetError();
            return false;
        }
        if (got.freq != rate || got.channels != 2 || got.format != AUDIO_S16SYS) {
            SDL_CloseAudio();
            err = "SDL gave " + std::to_string(got.freq) + " Hz, " + std::to_string(got.channels) + " ch";
            return false;
        }
        meter_.rate = got.freq;
        open_ = true;
        SDL_PauseAudio(0);
        return true;
#endif
    }

    void stop() override {
        if (open_) {
#ifdef TP_SDL2
            SDL_CloseAudioDevice(dev_);
#else
            SDL_PauseAudio(1);
            SDL_CloseAudio();
#endif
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
#ifdef TP_SDL2
    SDL_AudioDeviceID dev_ = 0;
#endif
    bool open_ = false;
};

// ---- MI_AO -------------------------------------------------------------

class MiaoAudio : public AudioOut {
public:
    const char* name() const override { return "MI_AO"; }

#ifdef TP_HAVE_MIAO
    bool start(int rate, int block, FillFn fill, std::string& err) override {
        stop();
        stats.reset();
        meter_ = Meter{std::move(fill), &stats, rate};
        block_ = block;
        MI_SYS_Init();
        MI_AUDIO_Attr_t attr = {};
        attr.eBitwidth = E_MI_AUDIO_BIT_WIDTH_16;
        attr.eWorkmode = E_MI_AUDIO_MODE_I2S_MASTER;
        attr.u32FrmNum = 6;
        attr.u32PtNumPerFrm = static_cast<MI_U32>(block);
        attr.u32ChnCnt = 2;
        attr.eSoundmode = E_MI_AUDIO_SOUND_MODE_STEREO;
        attr.eSamplerate = static_cast<MI_AUDIO_SampleRate_e>(rate);
        if (MI_AO_SetPubAttr(0, &attr) != MI_SUCCESS) { err = "MI_AO_SetPubAttr failed"; return false; }
        if (MI_AO_Enable(0) != MI_SUCCESS) { err = "MI_AO_Enable failed (is audioserver still running?)"; return false; }
        if (MI_AO_EnableChn(0, 0) != MI_SUCCESS) { MI_AO_Disable(0); err = "MI_AO_EnableChn failed"; return false; }
        running_ = true;
        if (pthread_create(&thread_, nullptr, &MiaoAudio::thread_main, this) != 0) {
            running_ = false;
            MI_AO_DisableChn(0, 0);
            MI_AO_Disable(0);
            err = "cannot start audio thread";
            return false;
        }
        open_ = true;
        return true;
    }

    void stop() override {
        if (!open_) return;
        running_ = false;
        pthread_join(thread_, nullptr);
        MI_AO_ClearChnBuf(0, 0);
        MI_AO_DisableChn(0, 0);
        MI_AO_Disable(0);
        open_ = false;
    }
#else
    bool start(int, int, FillFn, std::string& err) override {
        err = "MI_AO not built in (desktop build)";
        return false;
    }
    void stop() override {}
#endif

    ~MiaoAudio() override { stop(); }

private:
#ifdef TP_HAVE_MIAO
    static void* thread_main(void* user) {
        auto* self = static_cast<MiaoAudio*>(user);
        std::vector<int16_t> buf(static_cast<size_t>(self->block_) * 2);
        while (self->running_) {
            self->meter_.run(buf.data(), self->block_);
            MI_AUDIO_Frame_t frame = {};
            frame.eBitwidth = E_MI_AUDIO_BIT_WIDTH_16;
            frame.eSoundmode = E_MI_AUDIO_SOUND_MODE_STEREO;
            frame.u32Len = static_cast<MI_U32>(buf.size() * sizeof(int16_t));
            frame.apVirAddr[0] = buf.data();
            // Blocks while the device's queue is full, which paces this loop.
            while (self->running_ && MI_AO_SendFrame(0, 0, &frame, -1) != MI_SUCCESS) usleep(1000);
        }
        return nullptr;
    }
    pthread_t thread_{};
    int block_ = 1024;
#endif
#ifdef TP_HAVE_MIAO
    Meter meter_;
    std::atomic<bool> running_{false};
    bool open_ = false;
#endif
};

}  // namespace

AudioOut* make_sdl_audio() { return new SdlAudio(); }
AudioOut* make_miao_audio() { return new MiaoAudio(); }

}  // namespace tp
