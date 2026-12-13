#include "player.h"
#include "vfs.h"

#include <time.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace tp {

namespace {
const int kRowsBefore = 12;
const int kRowsAfter = 12;
const size_t kMaxSnapshots = 64;
const int kWavePoints = 160;
}  // namespace

double monotonic_seconds() {
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}

Player::Player(Database& db, Scanner& scanner, AudioOut* out, int sample_rate, int block)
    : db_(db), scanner_(scanner), out_(out), rate_(sample_rate), block_(block) {
    // MI_AO keeps about six buffers queued; SDL about two.
    latency_ = (std::string(out_->name()) == "MI_AO" ? 6.0 : 2.0) * block / sample_rate;
    std::string err;
    if (!out_->start(rate_, block_, [this](int16_t* b, int n) { fill(b, n); }, err))
        error_ = std::string("No audio output: ") + err;
}

Player::~Player() {
    out_->stop();
    std::lock_guard<std::mutex> lock(mu_);
    current_.reset();
}

// ---- audio thread ------------------------------------------------------

void Player::fill(int16_t* out, int frames) {
    std::memset(out, 0, static_cast<size_t>(frames) * 4);
    std::lock_guard<std::mutex> lock(mu_);
    if (!current_ || paused_ || ended_) return;
    Song& song = *current_->song;
    int got = song.render(out, frames);
    if (got < frames) ended_ = true;

    Snapshot s;
    s.audible_at = monotonic_seconds() + latency_ + visual_delay;
    s.position = song.position();
    song.channel_levels(s.levels);
    int peak = 0;
    s.wave.resize(kWavePoints);
    for (int i = 0; i < got; ++i) peak = std::max(peak, std::abs(static_cast<int>(out[2 * i])));
    for (int p = 0; p < kWavePoints; ++p) {
        int i = got > 0 ? p * (got - 1) / (kWavePoints - 1) : 0;
        s.wave[p] = got > 0 ? (out[2 * i] + out[2 * i + 1]) / 65536.0f : 0.0f;
    }
    s.master = peak / 32768.0f;
    s.has_pattern = song.pattern_window(kRowsBefore, kRowsAfter, s.pattern);
    s.has_notes = !s.has_pattern && song.channel_notes(s.notes);
    snaps_.push_back(std::move(s));
    while (snaps_.size() > kMaxSnapshots) snaps_.pop_front();
}

// ---- what the UI reads -------------------------------------------------

bool Player::snapshot(Snapshot& out) {
    std::lock_guard<std::mutex> lock(mu_);
    if (snaps_.empty()) return false;
    double now = monotonic_seconds();
    const Snapshot* best = nullptr;
    for (auto& s : snaps_) {
        if (s.audible_at <= now) best = &s;
        else break;
    }
    out = best ? *best : snaps_.front();
    return true;
}

double Player::position() {
    Snapshot s;
    return snapshot(s) ? s.position : 0.0;
}

// ---- starting playback -------------------------------------------------

long Player::subsong_id_for(const std::string& path, int subsong) {
    if (!scanner_.index_file(path)) return 0;
    return db_.subsong_id(path, subsong);
}

bool Player::start(const std::string& path, int subsong) {
    std::string err;
    std::string local = vfs_local(path, &err);  // zip members are extracted first
    std::unique_ptr<Song> song = local.empty() ? nullptr : open_song(local, subsong, err);
    if (!song) {
        error_ = err;
        return false;
    }
    std::unique_ptr<NowPlaying> np(new NowPlaying());
    np->path = path;
    np->subsong = song->subsong;
    np->subsong_id = subsong_id_for(path, song->subsong);
    np->song = std::move(song);
    {
        std::lock_guard<std::mutex> lock(mu_);
        current_ = std::move(np);  // the old song is freed here, under the lock
        snaps_.clear();
        ended_ = false;
        paused_ = false;
    }
    counted_ = false;
    error_.clear();
    return true;
}

bool Player::play_now(const std::string& path, int subsong) {
    if (subsong < 0) {
        long track = 0;
        if (scanner_.index_file(path)) {
            auto rows = db_.subsongs_for_path(path);
            if (!rows.empty()) track = rows[0].track_id;
        }
        subsong = track ? db_.default_subsong(track) : -1;
    }
    if (!start(path, subsong)) return false;
    long id = current_->subsong_id;
    if (id && !shuffler_) {
        auto q = db_.queue();
        int pos = db_.queue_position();
        int at = pos >= 0 && pos < static_cast<int>(q.size()) ? pos + 1 : static_cast<int>(q.size());
        q.insert(q.begin() + at, id);
        db_.set_queue(q);
        db_.set_queue_position(at);
    }
    return true;
}

bool Player::play_queue_index(int index) {
    auto q = db_.queue();
    while (index >= 0 && index < static_cast<int>(q.size())) {
        std::string path;
        int sub;
        db_.set_queue_position(index);
        if (db_.resolve(q[index], path, sub) && start(path, sub)) return true;
        ++index;  // file missing: skip it
    }
    return false;
}

void Player::enqueue(const std::vector<long>& ids, bool next_up) {
    auto q = db_.queue();
    int pos = db_.queue_position();
    if (next_up) {
        int at = pos >= 0 && pos < static_cast<int>(q.size()) ? pos + 1 : static_cast<int>(q.size());
        q.insert(q.begin() + at, ids.begin(), ids.end());
    } else {
        q.insert(q.end(), ids.begin(), ids.end());
    }
    db_.set_queue(q);
}

std::vector<long> Player::ids_for(const std::vector<std::pair<std::string, int>>& items) {
    std::vector<long> ids;
    for (auto& it : items) {
        if (!scanner_.index_file(it.first)) continue;
        for (auto& r : db_.subsongs_for_path(it.first))
            if (it.second < 0 || r.subsong == it.second) ids.push_back(r.id);
    }
    return ids;
}

void Player::clear_queue() {
    db_.set_queue({});
    db_.set_queue_position(-1);
}

bool Player::start_shuffle(const std::string& folder) {
    auto entries = collect_entries(folder, db_);
    if (entries.empty()) {
        error_ = "No playable files here";
        return false;
    }
    shuffler_.reset(new Shuffler(db_, folder, std::move(entries)));
    return next_shuffle();
}

bool Player::next_shuffle() {
    for (size_t i = 0; i < shuffler_->size(); ++i) {
        Entry e;
        if (!shuffler_->next(e)) break;
        if (start(e.first, e.second)) return true;
    }
    shuffler_.reset();
    return false;
}

// ---- transport ---------------------------------------------------------

void Player::toggle_pause() {
    if (!current_) {
        if (!db_.queue().empty()) play_queue_index(std::max(0, db_.queue_position()));
        return;
    }
    paused_ = !paused_;
}

void Player::stop() {
    std::lock_guard<std::mutex> lock(mu_);
    current_.reset();
    snaps_.clear();
}

bool Player::next() {
    if (shuffler_) return next_shuffle();
    if (play_queue_index(db_.queue_position() + 1)) return true;
    stop();
    return false;
}

bool Player::previous() {
    if ((current_ && position() > 3.0) || shuffler_) {
        seek(0);
        return true;
    }
    int pos = db_.queue_position();
    if (pos > 0) return play_queue_index(pos - 1);
    seek(0);
    return true;
}

void Player::seek(double seconds) {
    std::lock_guard<std::mutex> lock(mu_);
    if (!current_) return;
    current_->song->seek(seconds);
    snaps_.clear();
    ended_ = false;
}

bool Player::select_subsong(int index) {
    if (!current_ || index < 0 || index >= current_->song->subsong_count) return false;
    std::string path = current_->path;
    bool ok = start(path, index);
    if (ok && !shuffler_ && current_->subsong_id) {
        auto q = db_.queue();
        int pos = db_.queue_position();
        if (pos >= 0 && pos < static_cast<int>(q.size())) {
            q[pos] = current_->subsong_id;
            db_.set_queue(q);
        }
    }
    return ok;
}

void Player::set_rating(int rating) {
    if (current_ && current_->subsong_id) db_.set_rating(current_->subsong_id, rating);
}

int Player::rating() {
    SubsongRow r;
    if (current_ && current_->subsong_id && db_.subsong(current_->subsong_id, r)) return r.rating;
    return 0;
}

void Player::update() {
    if (!current_) return;
    double pos;
    {
        std::lock_guard<std::mutex> lock(mu_);
        pos = current_->song->position();
    }
    if (!counted_ && current_->subsong_id && (ended_ || pos >= play_count_seconds)) {
        db_.record_play(current_->subsong_id);
        counted_ = true;
    }
    if (ended_) next();
}

}  // namespace tp
