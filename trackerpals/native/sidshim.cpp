// A small C interface over libsidplayfp (which only has a C++ API), so the
// Python engine can load it with ctypes. Build with `make` in this folder.

#include <cstdio>
#include <cstring>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include <sidplayfp/SidConfig.h>
#include <sidplayfp/SidInfo.h>
#include <sidplayfp/SidTune.h>
#include <sidplayfp/SidTuneInfo.h>
#include <sidplayfp/builders/residfp.h>
#include <sidplayfp/sidplayfp.h>

namespace {

struct Player {
    sidplayfp engine;
    std::unique_ptr<ReSIDfpBuilder> builder;
    std::unique_ptr<SidTune> tune;
    std::vector<uint8_t> kernal, basic, chargen;
    std::string error;
};

std::vector<uint8_t> read_rom(const char* dir, const char* name, size_t size) {
    std::vector<uint8_t> data;
    if (!dir || !*dir) return data;
    std::string path = std::string(dir) + "/" + name;
    std::ifstream f(path, std::ios::binary);
    if (!f) return data;
    data.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    if (data.size() != size) data.clear();
    return data;
}

void set_error(char* out, int len, const std::string& msg) {
    if (out && len > 0) {
        std::snprintf(out, static_cast<size_t>(len), "%s", msg.c_str());
    }
}

}  // namespace

extern "C" {

void* tp_sid_open(const char* path, int sample_rate, const char* rom_dir, char* err, int err_len) {
    auto* p = new Player();
    p->kernal = read_rom(rom_dir, "kernal", 8192);
    p->basic = read_rom(rom_dir, "basic", 8192);
    p->chargen = read_rom(rom_dir, "chargen", 4096);
    p->engine.setRoms(p->kernal.empty() ? nullptr : p->kernal.data(),
                      p->basic.empty() ? nullptr : p->basic.data(),
                      p->chargen.empty() ? nullptr : p->chargen.data());

    p->tune.reset(new SidTune(path));
    if (!p->tune->getStatus()) {
        set_error(err, err_len, p->tune->statusString());
        delete p;
        return nullptr;
    }
    p->builder.reset(new ReSIDfpBuilder("trackerpals"));
    p->builder->create(p->engine.info().maxsids());
    if (!p->builder->getStatus()) {
        set_error(err, err_len, p->builder->error());
        delete p;
        return nullptr;
    }
    SidConfig cfg = p->engine.config();
    cfg.frequency = static_cast<uint_least32_t>(sample_rate);
    cfg.samplingMethod = SidConfig::INTERPOLATE;
    cfg.fastSampling = false;
    cfg.playback = SidConfig::STEREO;
    cfg.sidEmulation = p->builder.get();
    if (!p->engine.config(cfg)) {
        set_error(err, err_len, p->engine.error());
        delete p;
        return nullptr;
    }
    return p;
}

int tp_sid_song_count(void* h) {
    return static_cast<int>(static_cast<Player*>(h)->tune->getInfo()->songs());
}

int tp_sid_start_song(void* h) {
    return static_cast<int>(static_cast<Player*>(h)->tune->getInfo()->startSong());
}

int tp_sid_sid_count(void* h) {
    return static_cast<int>(static_cast<Player*>(h)->tune->getInfo()->sidChips());
}

// 0 = title, 1 = author, 2 = released
const char* tp_sid_info_string(void* h, int i) {
    const SidTuneInfo* info = static_cast<Player*>(h)->tune->getInfo();
    if (i < 0 || static_cast<unsigned>(i) >= info->numberOfInfoStrings()) return "";
    return info->infoString(static_cast<unsigned>(i));
}

const char* tp_sid_format(void* h) {
    return static_cast<Player*>(h)->tune->getInfo()->formatString();
}

// song is 1-based, as in the SID file format.
int tp_sid_select(void* h, int song, char* err, int err_len) {
    auto* p = static_cast<Player*>(h);
    p->tune->selectSong(static_cast<unsigned>(song));
    if (!p->engine.load(p->tune.get())) {
        set_error(err, err_len, p->engine.error());
        return 0;
    }
    return 1;
}

// count = number of int16 samples (frames * 2 for stereo). Returns samples written.
int tp_sid_play(void* h, short* buffer, int count) {
    return static_cast<int>(static_cast<Player*>(h)->engine.play(buffer, static_cast<uint_least32_t>(count)));
}

unsigned tp_sid_time_ms(void* h) {
    return static_cast<unsigned>(static_cast<Player*>(h)->engine.timeMs());
}

int tp_sid_status(void* h, int sid, unsigned char* regs32) {
    return static_cast<Player*>(h)->engine.getSidStatus(static_cast<unsigned>(sid), regs32) ? 1 : 0;
}

void tp_sid_mute(void* h, int sid, int voice, int mute) {
    static_cast<Player*>(h)->engine.mute(static_cast<unsigned>(sid), static_cast<unsigned>(voice), mute != 0);
}

int tp_sid_is_pal(void* h) {
    return static_cast<Player*>(h)->tune->getInfo()->clockSpeed() != SidTuneInfo::CLOCK_NTSC ? 1 : 0;
}

void tp_sid_close(void* h) {
    delete static_cast<Player*>(h);
}

}  // extern "C"
