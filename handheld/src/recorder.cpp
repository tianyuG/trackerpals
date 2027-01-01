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

const int64_t kMaxFile = 3900LL * 1000 * 1000;  // FAT32 takes at most 4 GB in one file
const uint64_t kMinFree = 64ull * 1024 * 1024;  // leave the card some room
const int kQuality = 80;
const int kSeekHeadRoom = 96;                   // bytes kept for the seek head, filled in at the end

// Matroska (EBML) pieces.
struct Ebml {
    std::vector<uint8_t> b;
    void id(uint32_t v) {
        int n = v > 0xFFFFFF ? 4 : v > 0xFFFF ? 3 : v > 0xFF ? 2 : 1;
        for (int i = n - 1; i >= 0; --i) b.push_back(static_cast<uint8_t>(v >> (8 * i)));
    }
    void size(uint64_t v) {  // the shortest form
        int n = 1;
        while (n < 8 && v >= (1ull << (7 * n)) - 1) ++n;
        for (int i = n - 1; i >= 0; --i) {
            uint8_t byte = static_cast<uint8_t>(v >> (8 * i));
            if (i == n - 1) byte |= static_cast<uint8_t>(0x80 >> (n - 1));
            b.push_back(byte);
        }
    }
    void size8(uint64_t v) {  // always 8 bytes, to be patched later
        b.push_back(0x01);
        for (int i = 6; i >= 0; --i) b.push_back(static_cast<uint8_t>(v >> (8 * i)));
    }
    void uint(uint32_t i, uint64_t v) {
        int n = 1;
        while (n < 8 && (v >> (8 * n))) ++n;
        id(i);
        size(static_cast<uint64_t>(n));
        for (int k = n - 1; k >= 0; --k) b.push_back(static_cast<uint8_t>(v >> (8 * k)));
    }
    void f64(uint32_t i, double v) {
        id(i);
        size(8);
        uint64_t u;
        std::memcpy(&u, &v, 8);
        for (int k = 7; k >= 0; --k) b.push_back(static_cast<uint8_t>(u >> (8 * k)));
    }
    void str(uint32_t i, const std::string& v) {
        id(i);
        size(v.size());
        b.insert(b.end(), v.begin(), v.end());
    }
    void master(uint32_t i, const Ebml& inner) {
        id(i);
        size(inner.b.size());
        b.insert(b.end(), inner.b.begin(), inner.b.end());
    }
};

std::vector<uint8_t> size8_bytes(uint64_t v) {
    Ebml e;
    e.size8(v);
    return e.b;
}

}  // namespace

bool Recorder::start(const std::string& path, int w, int h, int fps, int rate, double audio_delay, std::string& err) {
    stop();
    path_ = first_path_ = path;
    part_ = 1;
    part_start_ms_ = 0;
    problem_.clear();
    w_ = w;
    h_ = h;
    fps_ = fps;
    rate_ = rate;
    written_frames_ = 0;
    written_audio_ = 0;
    last_index_ = -1;
    quit_ = false;
    full_ = false;
    if (!open_part(err)) return false;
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
    write_audio(true);
    finish_part();
    path_ = first_path_;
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
                continue;
            }
            f = std::move(frames_.front());
            frames_.pop_front();
        }
        if (full_ || !f_) continue;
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
        // Frames left out leave a gap in the times: players hold the one before.
        int64_t ms = static_cast<int64_t>(f.index) * 1000 / fps_;
        written_frames_ = f.index + 1;
        write_audio(false);  // the sound up to this frame, then the frame
        block(1, ms, jpeg_.data(), jpeg_.size());
        // Near the file size limit, go on in a new file; stop if the card is full.
        struct statvfs st;
        bool card_full = f.index % 30 == 0 && statvfs(first_path_.c_str(), &st) == 0 &&
                         static_cast<uint64_t>(st.f_bavail) * st.f_frsize < kMinFree;
        std::string err;
        if (!card_full && tell() > kMaxFile) {
            finish_part();
            ++part_;
            part_start_ms_ = ms + 1000 / fps_;
            if (!open_part(err)) {
                std::lock_guard<std::mutex> lock(mu_);
                problem_ = "The next video file could not be made";
                full_ = true;
            }
        }
        if (card_full) {
            std::lock_guard<std::mutex> lock(mu_);
            problem_ = "The card is nearly full";
            full_ = true;
        }
    }
}

void Recorder::write_audio(bool all) {
    if (!f_) return;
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
    // In pieces of at most a quarter second, each with its own time.
    size_t piece = static_cast<size_t>(rate_ / 4) * 2;
    for (size_t at = 0; at < take.size(); at += piece) {
        size_t n = std::min(piece, take.size() - at);
        block(2, written_audio_ * 1000 / rate_, &take[at], n * 2);
        written_audio_ += static_cast<int64_t>(n / 2);
    }
}

int64_t Recorder::tell() { return static_cast<int64_t>(ftello(f_)); }

void Recorder::put(const std::vector<uint8_t>& b) { fwrite(b.data(), 1, b.size(), f_); }

void Recorder::patch(int64_t pos, const std::vector<uint8_t>& b) {
    int64_t end = tell();
    fseeko(f_, static_cast<off_t>(pos), SEEK_SET);
    put(b);
    fseeko(f_, static_cast<off_t>(end), SEEK_SET);
}

bool Recorder::open_part(std::string& err) {
    path_ = first_path_;
    if (part_ > 1) {
        size_t dot = path_.rfind('.');
        path_ = path_.substr(0, dot) + "-" + std::to_string(part_) + path_.substr(dot);
    }
    f_ = fopen(path_.c_str(), "wb");
    if (!f_) {
        err = strerror(errno);
        return false;
    }
    cluster_at_ = -1;
    cues_.clear();
    last_ms_ = 0;
    Ebml head, h;
    h.uint(0x4286, 1);  // EBMLVersion
    h.uint(0x42F7, 1);  // EBMLReadVersion
    h.uint(0x42F2, 4);  // EBMLMaxIDLength
    h.uint(0x42F3, 8);  // EBMLMaxSizeLength
    h.str(0x4282, "matroska");
    h.uint(0x4287, 4);  // DocTypeVersion
    h.uint(0x4285, 2);  // DocTypeReadVersion
    head.master(0x1A45DFA3, h);
    put(head.b);
    Ebml seg;
    seg.id(0x18538067);
    put(seg.b);
    segment_size_at_ = tell();
    put(size8_bytes(0));
    segment_data_ = tell();
    // Room for the seek head, written at the end: a Void element for now.
    seekhead_at_ = tell();
    Ebml room;
    room.id(0xEC);
    room.size8(kSeekHeadRoom - 9);
    room.b.resize(kSeekHeadRoom, 0);
    put(room.b);
    info_at_ = tell();
    Ebml info, i;
    i.uint(0x2AD7B1, 1000000);  // TimestampScale: milliseconds
    i.str(0x4D80, "TrackerPals");
    i.str(0x5741, "TrackerPals");
    i.f64(0x4489, 0);  // Duration, filled in at the end
    info.master(0x1549A966, i);
    put(info.b);
    duration_at_ = info_at_ + static_cast<int64_t>(info.b.size()) - 8;
    tracks_at_ = tell();
    Ebml video, vt, v, audio, at, a, tracks, all;
    v.uint(0xB0, static_cast<uint64_t>(w_));
    v.uint(0xBA, static_cast<uint64_t>(h_));
    vt.uint(0xD7, 1);  // TrackNumber
    vt.uint(0x73C5, 1);  // TrackUID
    vt.uint(0x83, 1);  // video
    vt.uint(0x9C, 0);  // FlagLacing
    vt.str(0x86, "V_MJPEG");
    vt.uint(0x23E383, static_cast<uint64_t>(1000000000 / fps_));  // DefaultDuration, ns
    vt.master(0xE0, v);
    video.master(0xAE, vt);
    a.f64(0xB5, rate_);
    a.uint(0x9F, 2);
    a.uint(0x6264, 16);
    at.uint(0xD7, 2);
    at.uint(0x73C5, 2);
    at.uint(0x83, 2);  // audio
    at.uint(0x9C, 0);
    at.str(0x86, "A_PCM/INT/LIT");
    at.master(0xE1, a);
    audio.master(0xAE, at);
    all.b = video.b;
    all.b.insert(all.b.end(), audio.b.begin(), audio.b.end());
    tracks.master(0x1654AE6B, all);
    put(tracks.b);
    return true;
}

void Recorder::close_cluster() {
    if (cluster_at_ < 0) return;
    patch(cluster_at_ + 4, size8_bytes(static_cast<uint64_t>(tell() - cluster_at_ - 12)));
    cluster_at_ = -1;
}

void Recorder::block(int track, int64_t ms_total, const void* data, size_t size) {
    int64_t ms = std::max<int64_t>(0, ms_total - part_start_ms_);
    // A new cluster every 5 seconds of picture, and before the times drift too far.
    if (cluster_at_ < 0 || (track == 1 && ms - cluster_ms_ >= 5000) || ms - cluster_ms_ > 30000 || ms - cluster_ms_ < -30000) {
        close_cluster();
        cluster_at_ = tell();
        cluster_ms_ = ms;
        cues_.push_back({ms, cluster_at_ - segment_data_});
        Ebml c;
        c.id(0x1F43B675);
        c.size8(0);
        c.uint(0xE7, static_cast<uint64_t>(ms));  // the cluster's time
        put(c.b);
    }
    Ebml b;
    b.id(0xA3);  // SimpleBlock
    b.size(4 + size);
    b.b.push_back(static_cast<uint8_t>(0x80 | track));
    int16_t rel = static_cast<int16_t>(ms - cluster_ms_);
    b.b.push_back(static_cast<uint8_t>(static_cast<uint16_t>(rel) >> 8));
    b.b.push_back(static_cast<uint8_t>(rel & 0xFF));
    b.b.push_back(0x80);  // a key frame
    put(b.b);
    fwrite(data, 1, size, f_);
    last_ms_ = std::max(last_ms_, ms + (track == 1 ? 1000 / fps_ : 0));
}

void Recorder::finish_part() {
    if (!f_) return;
    close_cluster();
    // Where each cluster starts, so players can seek.
    int64_t cues_at = tell();
    Ebml cues, points;
    for (const auto& c : cues_) {
        Ebml point, inner, pos;
        pos.uint(0xF7, 1);
        pos.uint(0xF1, static_cast<uint64_t>(c.second));
        inner.uint(0xB3, static_cast<uint64_t>(c.first));
        inner.master(0xB7, pos);
        point.master(0xBB, inner);
        points.b.insert(points.b.end(), point.b.begin(), point.b.end());
    }
    cues.master(0x1C53BB6B, points);
    if (!cues_.empty()) put(cues.b);
    int64_t end = tell();
    // The seek head, in the room kept for it, and a Void for what is left.
    Ebml seek, entries;
    auto entry = [&](uint32_t id, int64_t at) {
        Ebml e, idb, inner;
        idb.id(id);
        inner.id(0x53AB);
        inner.size(idb.b.size());
        inner.b.insert(inner.b.end(), idb.b.begin(), idb.b.end());
        inner.uint(0x53AC, static_cast<uint64_t>(at - segment_data_));
        e.master(0x4DBB, inner);
        entries.b.insert(entries.b.end(), e.b.begin(), e.b.end());
    };
    entry(0x1549A966, info_at_);
    entry(0x1654AE6B, tracks_at_);
    if (!cues_.empty()) entry(0x1C53BB6B, cues_at);
    seek.master(0x114D9B74, entries);
    int left = kSeekHeadRoom - static_cast<int>(seek.b.size());
    if (left >= 2) {
        Ebml v;
        v.id(0xEC);
        v.size(static_cast<uint64_t>(left - 2));
        v.b.resize(static_cast<size_t>(left), 0);
        seek.b.insert(seek.b.end(), v.b.begin(), v.b.end());
        patch(seekhead_at_, seek.b);
    }
    Ebml d;
    d.f64(0x4489, static_cast<double>(last_ms_));
    patch(duration_at_ - 3, d.b);
    patch(segment_size_at_, size8_bytes(static_cast<uint64_t>(end - segment_data_)));
    fclose(f_);
    f_ = nullptr;
}

}  // namespace tp
