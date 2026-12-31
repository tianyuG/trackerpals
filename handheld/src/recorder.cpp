#include "recorder.h"

#include <sys/statvfs.h>
#include <time.h>

#include <cmath>
#include <cstring>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STB_IMAGE_WRITE_STATIC
#define STBI_WRITE_NO_STDIO
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wunused-function"
#include "stb_image_write.h"
#pragma GCC diagnostic pop

namespace tp {

namespace {

double now_s() {
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}

const uint32_t kMaxFile = 1900u * 1024 * 1024;  // a plain AVI stays under 2 GB
const uint64_t kMinFree = 64ull * 1024 * 1024;   // leave the card some room
const int kQuality = 80;

// Little-endian writers into a byte buffer.
struct Bytes {
    std::vector<uint8_t> b;
    void u32(uint32_t v) { for (int i = 0; i < 4; ++i) b.push_back(static_cast<uint8_t>(v >> (8 * i))); }
    void u16(uint16_t v) { b.push_back(static_cast<uint8_t>(v)); b.push_back(static_cast<uint8_t>(v >> 8)); }
    void id(const char* s) { b.insert(b.end(), s, s + 4); }
    size_t at() const { return b.size(); }
    void put32(size_t pos, uint32_t v) { for (int i = 0; i < 4; ++i) b[pos + i] = static_cast<uint8_t>(v >> (8 * i)); }
};

// Where the numbers that are only known at the end sit in the header.
struct Layout {
    size_t riff_size, hdrl_size, total_frames, video_length, audio_length, movi_size, movi_id;
};
Layout g_layout;

}  // namespace

bool Recorder::start(const std::string& path, int w, int h, int fps, int rate, double audio_delay, std::string& err) {
    stop();
    f_ = fopen(path.c_str(), "wb");
    if (!f_) {
        err = strerror(errno);
        return false;
    }
    path_ = path;
    problem_.clear();
    w_ = w;
    h_ = h;
    fps_ = fps;
    rate_ = rate;
    written_frames_ = 0;
    written_audio_ = 0;
    biggest_ = 0;
    index_.clear();
    last_index_ = -1;
    quit_ = false;
    full_ = false;
    write_header();
    t0_ = now_s();
    {
        std::lock_guard<std::mutex> lock(audio_mu_);
        // Sound is made a little before it is heard: start with that much silence.
        int64_t lead = static_cast<int64_t>(std::max(0.0, audio_delay) * rate);
        audio_.assign(static_cast<size_t>(lead) * 2, 0);
        audio_frames_ = lead;
    }
    active_ = true;
    worker_ = std::thread([this] { run(); });
    return true;
}

std::string Recorder::stop() {
    if (!active_ && !worker_.joinable()) return "";
    active_ = false;
    {
        std::lock_guard<std::mutex> lock(mu_);
        quit_ = true;
    }
    cv_.notify_all();
    if (worker_.joinable()) worker_.join();
    frames_.clear();
    finish();
    std::string p = problem_;
    problem_.clear();
    return p;
}

std::string Recorder::take_problem() {
    if (!full_) return "";
    std::lock_guard<std::mutex> lock(mu_);
    return problem_;
}

double Recorder::seconds() const { return active_ ? now_s() - t0_ : 0; }

int Recorder::frame_index_now() const { return static_cast<int>(std::floor((now_s() - t0_) * fps_)); }

bool Recorder::wants_frame() const {
    if (!active_ || full_) return false;
    std::lock_guard<std::mutex> lock(const_cast<std::mutex&>(mu_));
    return frame_index_now() > last_index_ && frames_.size() < 2;
}

void Recorder::frame_xrgb(const void* pixels, int pitch, int w, int h) {
    if (!wants_frame() || w != w_ || h != h_) return;
    Frame f;
    f.w = w;
    f.h = h;
    f.px.resize(static_cast<size_t>(w) * h * 4);
    for (int y = 0; y < h; ++y)
        std::memcpy(&f.px[static_cast<size_t>(y) * w * 4], static_cast<const uint8_t*>(pixels) + static_cast<size_t>(y) * pitch,
                    static_cast<size_t>(w) * 4);
    submit(std::move(f));
}

void Recorder::frame_rgba_bottom_up(const void* pixels, int w, int h) {
    if (!wants_frame() || w != w_ || h != h_) return;
    Frame f;
    f.w = w;
    f.h = h;
    f.rgba_bottom_up = true;
    const uint8_t* p = static_cast<const uint8_t*>(pixels);
    f.px.assign(p, p + static_cast<size_t>(w) * h * 4);
    submit(std::move(f));
}

void Recorder::submit(Frame&& f) {
    {
        std::lock_guard<std::mutex> lock(mu_);
        f.index = frame_index_now();
        if (f.index <= last_index_) return;
        last_index_ = f.index;
        frames_.push_back(std::move(f));
    }
    cv_.notify_one();
}

void Recorder::audio(const int16_t* samples, int frames) {
    if (!active_) return;
    std::lock_guard<std::mutex> lock(audio_mu_);
    // No sound for a while (nothing played yet, or the output closed): fill in
    // silence, so what comes next lines up with the picture.
    int64_t expected = static_cast<int64_t>((now_s() - t0_) * rate_);
    int64_t gap = expected - audio_frames_ - frames;
    if (gap > rate_ / 4) {
        audio_.insert(audio_.end(), static_cast<size_t>(gap) * 2, 0);
        audio_frames_ += gap;
    }
    audio_.insert(audio_.end(), samples, samples + static_cast<size_t>(frames) * 2);
    audio_frames_ += frames;
}

void Recorder::run() {
    for (;;) {
        Frame f;
        {
            std::unique_lock<std::mutex> lock(mu_);
            cv_.wait_for(lock, std::chrono::milliseconds(200), [this] { return quit_ || !frames_.empty(); });
            if (frames_.empty()) {
                if (quit_) return;
                write_audio(false);  // keep the sound flowing even if nothing moves
                continue;
            }
            f = std::move(frames_.front());
            frames_.pop_front();
        }
        if (full_) continue;
        // Frames left out: an empty chunk repeats the one before.
        while (written_frames_ < f.index) {
            chunk("00dc", nullptr, 0, false);
            ++written_frames_;
        }
        rgb_.resize(static_cast<size_t>(f.w) * f.h * 3);
        for (int y = 0; y < f.h; ++y) {
            const uint8_t* from = &f.px[static_cast<size_t>(f.rgba_bottom_up ? f.h - 1 - y : y) * f.w * 4];
            uint8_t* to = &rgb_[static_cast<size_t>(y) * f.w * 3];
            for (int x = 0; x < f.w; ++x, from += 4, to += 3) {
                if (f.rgba_bottom_up) {
                    to[0] = from[0], to[1] = from[1], to[2] = from[2];
                } else {
                    to[0] = from[2], to[1] = from[1], to[2] = from[0];
                }
            }
        }
        jpeg_.clear();
        stbi_write_jpg_to_func(
            [](void* ctx, void* data, int size) {
                auto* out = static_cast<std::vector<uint8_t>*>(ctx);
                out->insert(out->end(), static_cast<uint8_t*>(data), static_cast<uint8_t*>(data) + size);
            },
            &jpeg_, f.w, f.h, 3, rgb_.data(), kQuality);
        chunk("00dc", jpeg_.data(), static_cast<uint32_t>(jpeg_.size()), true);
        ++written_frames_;
        write_audio(false);
        // Stop before the file or the card is full.
        long pos = ftell(f_);
        struct statvfs st;
        bool card_full = written_frames_ % 30 == 0 && statvfs(path_.c_str(), &st) == 0 &&
                         static_cast<uint64_t>(st.f_bavail) * st.f_frsize < kMinFree;
        if (pos < 0 || static_cast<uint32_t>(pos) > kMaxFile || card_full) {
            std::lock_guard<std::mutex> lock(mu_);
            problem_ = card_full ? "The card is nearly full" : "The video reached its size limit";
            full_ = true;
        }
    }
}

void Recorder::write_audio(bool all) {
    std::vector<int16_t> take;
    {
        std::lock_guard<std::mutex> lock(audio_mu_);
        // Only up to where the picture has got, unless this is the end.
        int64_t upto = all ? written_audio_ + static_cast<int64_t>(audio_.size() / 2)
                           : static_cast<int64_t>(static_cast<double>(written_frames_) * rate_ / fps_);
        int64_t n = std::min<int64_t>(static_cast<int64_t>(audio_.size() / 2), upto - written_audio_);
        if (n <= 0) return;
        take.assign(audio_.begin(), audio_.begin() + n * 2);
        audio_.erase(audio_.begin(), audio_.begin() + n * 2);
    }
    if (full_ && !all) return;
    chunk("01wb", take.data(), static_cast<uint32_t>(take.size() * 2), true);
    written_audio_ += static_cast<int64_t>(take.size() / 2);
}

void Recorder::chunk(const char* id, const void* data, uint32_t size, bool key) {
    long pos = ftell(f_);
    IndexEntry e;
    std::memcpy(e.id, id, 4);
    e.flags = key ? 0x10 : 0;
    e.offset = static_cast<uint32_t>(pos) - movi_start_;
    e.size = size;
    index_.push_back(e);
    Bytes b;
    b.id(id);
    b.u32(size);
    fwrite(b.b.data(), 1, b.b.size(), f_);
    if (size) fwrite(data, 1, size, f_);
    if (size & 1) fputc(0, f_);
    biggest_ = std::max(biggest_, size);
}

void Recorder::write_header() {
    Bytes b;
    Layout& L = g_layout;
    b.id("RIFF");
    L.riff_size = b.at();
    b.u32(0);
    b.id("AVI ");
    b.id("LIST");
    L.hdrl_size = b.at();
    b.u32(0);
    b.id("hdrl");
    size_t hdrl_start = b.at();
    b.id("avih");
    b.u32(56);
    b.u32(static_cast<uint32_t>(1000000 / fps_));  // microseconds a frame
    b.u32(0);                                      // max bytes a second
    b.u32(0);
    b.u32(0x10 | 0x100);  // has an index, interleaved
    L.total_frames = b.at();
    b.u32(0);
    b.u32(0);
    b.u32(2);  // streams
    b.u32(1024 * 1024);
    b.u32(static_cast<uint32_t>(w_));
    b.u32(static_cast<uint32_t>(h_));
    for (int i = 0; i < 4; ++i) b.u32(0);
    // The picture: Motion JPEG.
    b.id("LIST");
    b.u32(4 + 8 + 56 + 8 + 40);
    b.id("strl");
    b.id("strh");
    b.u32(56);
    b.id("vids");
    b.id("MJPG");
    b.u32(0);
    b.u32(0);
    b.u32(0);
    b.u32(1);                              // scale
    b.u32(static_cast<uint32_t>(fps_));    // rate
    b.u32(0);
    L.video_length = b.at();
    b.u32(0);
    b.u32(1024 * 1024);
    b.u32(0xFFFFFFFF);
    b.u32(0);
    b.u16(0);
    b.u16(0);
    b.u16(static_cast<uint16_t>(w_));
    b.u16(static_cast<uint16_t>(h_));
    b.id("strf");
    b.u32(40);
    b.u32(40);
    b.u32(static_cast<uint32_t>(w_));
    b.u32(static_cast<uint32_t>(h_));
    b.u16(1);
    b.u16(24);
    b.id("MJPG");
    b.u32(static_cast<uint32_t>(w_ * h_ * 3));
    for (int i = 0; i < 4; ++i) b.u32(0);
    // The sound: 16-bit stereo PCM.
    b.id("LIST");
    b.u32(4 + 8 + 56 + 8 + 18);
    b.id("strl");
    b.id("strh");
    b.u32(56);
    b.id("auds");
    b.u32(0);
    b.u32(0);
    b.u32(0);
    b.u32(0);
    b.u32(1);                              // scale
    b.u32(static_cast<uint32_t>(rate_));   // rate
    b.u32(0);
    L.audio_length = b.at();
    b.u32(0);
    b.u32(static_cast<uint32_t>(rate_ * 4));
    b.u32(0xFFFFFFFF);
    b.u32(4);  // bytes a sample frame
    b.u16(0);
    b.u16(0);
    b.u16(0);
    b.u16(0);
    b.id("strf");
    b.u32(18);
    b.u16(1);  // PCM
    b.u16(2);
    b.u32(static_cast<uint32_t>(rate_));
    b.u32(static_cast<uint32_t>(rate_ * 4));
    b.u16(4);
    b.u16(16);
    b.u16(0);
    b.put32(L.hdrl_size, static_cast<uint32_t>(b.at() - hdrl_start + 4));
    b.id("LIST");
    L.movi_size = b.at();
    b.u32(0);
    L.movi_id = b.at();
    b.id("movi");
    fwrite(b.b.data(), 1, b.b.size(), f_);
    movi_start_ = static_cast<uint32_t>(L.movi_id);
}

void Recorder::finish() {
    if (!f_) return;
    write_audio(true);
    long movi_end = ftell(f_);
    Bytes idx;
    idx.id("idx1");
    idx.u32(static_cast<uint32_t>(index_.size() * 16));
    for (auto& e : index_) {
        idx.id(e.id);
        idx.u32(e.flags);
        idx.u32(e.offset);
        idx.u32(e.size);
    }
    fwrite(idx.b.data(), 1, idx.b.size(), f_);
    long end = ftell(f_);
    auto patch = [&](size_t pos, uint32_t v) {
        Bytes b;
        b.u32(v);
        fseek(f_, static_cast<long>(pos), SEEK_SET);
        fwrite(b.b.data(), 1, 4, f_);
    };
    const Layout& L = g_layout;
    patch(L.riff_size, static_cast<uint32_t>(end - 8));
    patch(L.total_frames, static_cast<uint32_t>(written_frames_));
    patch(L.video_length, static_cast<uint32_t>(written_frames_));
    patch(L.audio_length, static_cast<uint32_t>(written_audio_));
    patch(L.movi_size, static_cast<uint32_t>(movi_end - static_cast<long>(L.movi_id)));
    fclose(f_);
    f_ = nullptr;
}

}  // namespace tp
