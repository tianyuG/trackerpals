#include "player.h"
#include "recorder.h"
#include "vfs.h"

#include <time.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>

namespace tp {

namespace {
const int kRowsBefore = 12;
const int kRowsAfter = 12;
const size_t kMaxSnapshots = 128;
const int kPiece = 512;  // frames per snapshot, 11 ms
const int kWavePoints = 160;
const int kRingFrames = 32768;
const size_t kMaxStates = 128;
const size_t kMaxFolderTunes = 5000;
const double kFolderIndexSeconds = 5;
const double kPickIndexSeconds = 0.5;  // when one tune was picked: it already plays

// "C-5", "F#3 01 v40": 0 for C-0 up to 1 for B-9; -1 when it isn't a note.
float note_pitch(const std::string& cell) {
    static const int kSteps[] = {9, 11, 0, 2, 4, 5, 7};  // A to G
    if (cell.size() < 3 || cell[0] < 'A' || cell[0] > 'G' || cell[2] < '0' || cell[2] > '9') return -1;
    if (cell[1] != '-' && cell[1] != '#') return -1;
    int note = kSteps[cell[0] - 'A'] + (cell[1] == '#') + 12 * (cell[2] - '0');
    return std::min(1.0f, note / 119.0f);
}
}  // namespace

double monotonic_seconds() {
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}

Player::Player(Database& db, Scanner& scanner, AudioOut* out, int sample_rate, int block)
    : db_(db), scanner_(scanner), out_(out), rate_(sample_rate), block_(block) {
    latency_ = 2.0 * block / sample_rate;  // SDL keeps about two buffers queued
    // Opened at launch, so the first tune starts at once. (Opening it with the
    // first tune kept a buzz away while indexing, but made starting slow.)
    open_audio();
}

bool Player::open_audio() {
    if (audio_open_) return true;
    std::string err;
    if (!out_->start(rate_, block_, [this](int16_t* b, int n) { fill(b, n); }, err)) {
        error_ = std::string("No audio output: ") + err;
        return false;
    }
    audio_open_ = true;
    idle_since_ = monotonic_seconds();
    return true;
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
    // When this block is heard. The callback's timing wobbles, most of all when
    // sound starts, so follow it slowly to keep the picture even.
    double heard = monotonic_seconds() + latency_ + visual_delay;
    double drift = heard - clock_;
    clock_ = std::fabs(drift) > 0.1 ? heard : clock_ + drift * 0.05;
    double audible_at = clock_;
    clock_ += static_cast<double>(frames) / rate_;

    std::vector<Snapshot> parts;
    if (current_ && !paused_ && !ended_) {
        // In short pieces, so that pattern rows change on time and not only
        // once per block, which is 43 ms on the Brick Pro.
        Song& song = *current_->song;
        // No step for a while: the stick was let go, or the tune changed.
        if (scrub_budget_.load() >= 0 && monotonic_seconds() - scrub_step_at_ > 0.45) scrub_budget_ = -1;
        int budget = scrub_budget_.load(), limit = budget < 0 ? frames : std::min(frames, budget);
        if (budget >= 0) scrub_budget_ = budget - limit;
        for (int done = 0; done < limit && !ended_;) {
            int want = std::min(kPiece, limit - done);
            int got = song.render(out + 2 * done, want);
            if (got < want) ended_ = true;
            Snapshot s;
            s.audible_at = audible_at + static_cast<double>(done) / rate_;
            s.position = song.position();
            song.channel_levels(s.levels);
            s.has_pattern = song.pattern_window(kRowsBefore, kRowsAfter, s.pattern);
            s.has_notes = !s.has_pattern && song.channel_notes(s.notes);
            parts.push_back(std::move(s));
            done += want;
        }
        int peak = 0;
        std::vector<float> wave(kWavePoints);
        for (int i = 0; i < 2 * frames; i += 2) peak = std::max(peak, std::abs(static_cast<int>(out[i])));
        for (int p = 0; p < kWavePoints; ++p) {
            int i = p * (frames - 1) / (kWavePoints - 1);
            wave[static_cast<size_t>(p)] = (out[2 * i] + out[2 * i + 1]) / 65536.0f;
        }
        for (auto& s : parts) {
            s.master = peak / 32768.0f;
            s.wave = wave;
        }
    }

    if (Recorder* r = recorder_.load()) r->audio(out, frames);
    std::lock_guard<std::mutex> view(view_mu_);
    if (viewing_) {
        record(out, frames, audible_at);
        for (auto& s : parts) record_channels(s);
        if (parts.empty()) states_.push_back({audible_at, {}, {}});
        while (states_.size() > kMaxStates) states_.pop_front();
    }
    for (auto& s : parts) snaps_.push_back(std::move(s));
    while (snaps_.size() > kMaxSnapshots) snaps_.pop_front();
}

void Player::record_channels(const Snapshot& s) {
    ChannelState state;
    state.at = s.audible_at;
    state.levels = s.levels;
    if (pitches_.size() != s.levels.size()) pitches_.assign(s.levels.size(), 0.5f);
    const std::vector<std::string>* cells = s.has_notes ? &s.notes : nullptr;
    if (s.has_pattern) {
        int row = s.pattern.current_row - s.pattern.first_row;
        if (row >= 0 && row < static_cast<int>(s.pattern.rows.size())) cells = &s.pattern.rows[static_cast<size_t>(row)];
    }
    for (size_t c = 0; cells && c < pitches_.size() && c < cells->size(); ++c) {
        float pitch = note_pitch((*cells)[c]);
        if (pitch >= 0) pitches_[c] = pitch;
    }
    state.pitches = pitches_;
    states_.push_back(std::move(state));
}

void Player::record(const int16_t* out, int frames, double audible_at) {
    for (int i = 0; i < frames; ++i) {
        size_t at = static_cast<size_t>((ring_end_ + i) % kRingFrames) * 2;
        ring_[at] = out[2 * i];
        ring_[at + 1] = out[2 * i + 1];
    }
    ring_end_ += frames;
    ring_time_ = audible_at + static_cast<double>(frames) / rate_;
}

void Player::start_view() {
    std::lock_guard<std::mutex> lock(view_mu_);
    ring_.assign(static_cast<size_t>(kRingFrames) * 2, 0);
    ring_end_ = 0;
    ring_time_ = monotonic_seconds();
    states_.clear();
    pitches_.clear();
    viewing_ = true;
}

void Player::stop_view() {
    std::lock_guard<std::mutex> lock(view_mu_);
    viewing_ = false;
    std::vector<int16_t>().swap(ring_);
    states_.clear();
}

// ---- what the UI reads -------------------------------------------------

void Player::audio_view(AudioView& out, int frames) {
    out.left.assign(static_cast<size_t>(frames), 0.0f);
    out.right.assign(static_cast<size_t>(frames), 0.0f);
    out.levels.clear();
    out.pitches.clear();
    std::lock_guard<std::mutex> lock(view_mu_);
    if (!viewing_) return;
    double now = monotonic_seconds();
    long long end = ring_end_ + static_cast<long long>((now - ring_time_) * rate_) + frames / 2;
    end = std::min(end, ring_end_);
    for (int i = 0; i < frames; ++i) {
        long long f = end - frames + i;
        if (f < 0 || f < ring_end_ - kRingFrames) continue;
        size_t at = static_cast<size_t>(f % kRingFrames) * 2;
        out.left[static_cast<size_t>(i)] = ring_[at] / 32768.0f;
        out.right[static_cast<size_t>(i)] = ring_[at + 1] / 32768.0f;
    }
    for (auto& s : states_) {
        if (s.at > now) break;
        out.levels = s.levels;
        out.pitches = s.pitches;
    }
}

void Player::clear_snapshots() {
    std::lock_guard<std::mutex> lock(view_mu_);
    snaps_.clear();
}

bool Player::snapshot(Snapshot& out) {
    std::lock_guard<std::mutex> lock(view_mu_);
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
    M3u m3u = find_m3u(path);
    std::string local = vfs_local(path, &err);  // zip members are extracted first
    std::unique_ptr<Song> song = local.empty() ? nullptr : open_song(local, subsong, err, m3u);
    if (!song) {
        error_ = err;
        return false;
    }
    if (!open_audio()) return false;
    std::unique_ptr<NowPlaying> np(new NowPlaying());
    np->path = path;
    np->subsong = song->subsong;
    np->subsong_id = subsong_id_for(path, song->subsong);
    np->song = std::move(song);
    {
        std::lock_guard<std::mutex> lock(mu_);
        current_ = std::move(np);  // the old song is freed here, under the lock
        clear_snapshots();
        ended_ = false;
        paused_ = false;
    }
    counted_ = false;
    error_.clear();
    return true;
}

bool Player::play_from(const std::string& path, int subsong, const std::string& folder,
                       const std::vector<std::string>& files, int* left_out) {
    if (left_out) *left_out = 0;
    stop_shuffle();
    std::vector<SubsongRow> rows;
    if (scanner_.index_file(path)) rows = db_.subsongs_for_path(path);
    if (subsong < 0 && !rows.empty()) subsong = db_.default_subsong(rows[0].track_id);
    if (!start(path, subsong)) return false;
    long id = current_->subsong_id;
    if (!id) return true;

    auto is_it = [&](const QueueItem& q) { return q.id == id; };
    // Of a file with a guessed number of tracks the group has only the default one.
    auto same_file = [&](const QueueItem& q) {
        return std::any_of(rows.begin(), rows.end(), [&](const SubsongRow& r) { return r.id == q.id; });
    };
    auto group_from = [&](size_t first) {
        auto out = group_items(std::vector<std::string>(files.begin() + static_cast<long>(first), files.end()), folder,
                               kPickIndexSeconds, left_out);
        if (std::none_of(out.begin(), out.end(), is_it)) {
            auto other = std::find_if(out.begin(), out.end(), same_file);
            if (other == out.end()) out.clear();
            else other->id = id;
        }
        return out;
    };
    // A window around the tune, so a huge folder still fits the limit.
    size_t at = static_cast<size_t>(std::find(files.begin(), files.end(), path) - files.begin());
    size_t first = files.size() > kMaxFolderTunes && at > kMaxFolderTunes / 4 ? at - kMaxFolderTunes / 4 : 0;
    std::vector<QueueItem> items = group_from(first);
    // The files before it can have enough subsongs to fill the group.
    if (items.empty() && at > first && at < files.size()) items = group_from(at);
    if (items.size() < 2) {
        QueueItem item;
        item.id = id;
        items = {item};
        if (left_out) *left_out = 0;
    }
    int placed = place(items);
    int offset = static_cast<int>(std::find_if(items.begin(), items.end(), is_it) - items.begin());
    db_.set_queue_position(placed + offset);
    prepare_next(placed + offset);
    return true;
}

// Puts tunes into the queue after the tune playing now and returns where they
// start. A group that is playing is split there, and goes on after them. A folder already in the queue is moved there, not added again.
int Player::place(std::vector<QueueItem> items) {
    if (items.empty()) return static_cast<int>(db_.queue().size());
    renumber(items);  // screens make groups with numbers of their own
    auto q = db_.queue();
    int pos = db_.queue_position();
    int at = static_cast<int>(q.size());
    if (pos >= 0 && pos < at) at = pos + 1;  // what was coming up follows the new tunes
    bool one_group = items[0].group && items[0].group == items.back().group;
    if (one_group) {
        for (size_t i = 0; i < q.size(); ++i) {  // the list being played: stay in it
            if (!q[i].group || q[i].folder != items[0].folder || (i && q[i - 1].group == q[i].group)) continue;
            size_t n = 0;
            while (i + n < q.size() && n < items.size() && q[i + n].group == q[i].group && q[i + n].id == items[n].id) ++n;
            bool playing = pos >= static_cast<int>(i) && pos < static_cast<int>(i + n);
            if (playing && n == items.size() && (i + n == q.size() || q[i + n].group != q[i].group)) return static_cast<int>(i);
        }
        std::vector<QueueItem> kept;
        int before = 0;
        for (size_t i = 0; i < q.size(); ++i) {
            if (q[i].group && q[i].folder == items[0].folder) {
                if (static_cast<int>(i) < at) ++before;
            } else {
                kept.push_back(q[i]);
            }
        }
        at -= before;
        q.swap(kept);
    }
    q.insert(q.begin() + at, items.begin(), items.end());
    db_.set_queue(q);
    return at;
}

bool Player::play_queue_index(int index, int step) {
    auto q = db_.queue();
    while (index >= 0 && index < static_cast<int>(q.size())) {
        std::string path;
        int sub;
        if (!q[index].off && !db_.is_hidden(q[index].id) && db_.resolve(q[index].id, path, sub) && start(path, sub)) {
            db_.set_queue_position(index);
            prepare_next(index);
            return true;
        }
        index += step;
    }
    return false;
}

void Player::enqueue(const std::vector<QueueItem>& items, bool next_up) {
    auto q = db_.queue();
    int pos = db_.queue_position();
    if (next_up) {
        int at = pos >= 0 && pos < static_cast<int>(q.size()) ? pos + 1 : static_cast<int>(q.size());
        q.insert(q.begin() + at, items.begin(), items.end());
    } else {
        q.insert(q.end(), items.begin(), items.end());
    }
    db_.set_queue(q);
}

bool Player::play_items(const std::vector<QueueItem>& items, size_t start) {
    if (start >= items.size()) return false;
    stop_shuffle();
    return play_queue_index(place(items) + static_cast<int>(start));
}

std::vector<QueueItem> Player::playlist_group(const std::string& name, const std::vector<long>& ids) {
    std::vector<QueueItem> entries;
    for (long id : ids) {
        QueueItem item;
        item.id = id;
        entries.push_back(item);
    }
    return playlist_group(name, entries);
}

std::vector<QueueItem> Player::playlist_group(const std::string& name, const std::vector<QueueItem>& entries) {
    std::vector<QueueItem> out;
    long group = new_group();
    for (auto& e : entries) {
        if (db_.is_hidden(e.id)) continue;  // hidden files are never queued
        QueueItem item;
        item.id = e.id;
        item.off = e.off;
        item.group = group;
        item.folder = kPlaylistSource + name;
        out.push_back(item);
    }
    return out;
}

void Player::renumber(std::vector<QueueItem>& items) {
    std::map<long, long> numbers;  // the groups get numbers no queue group has
    for (auto& e : items) {
        if (!e.group) continue;
        auto it = numbers.find(e.group);
        if (it == numbers.end()) it = numbers.emplace(e.group, new_group()).first;
        e.group = it->second;
    }
}

size_t Player::add_to_queue(std::vector<QueueItem> items, Where where) {
    items.erase(std::remove_if(items.begin(), items.end(), [&](const QueueItem& q) { return db_.is_hidden(q.id); }), items.end());
    if (items.empty()) return 0;
    renumber(items);
    auto q = db_.queue();
    int pos = db_.queue_position(), n = static_cast<int>(q.size());
    bool next = where == Where::Next;
    int at = n;
    if (pos >= 0 && pos < n && where != Where::End) {
        at = pos + 1;
        if (!next) {
            // The end of the block playing: the other subsongs of this file
            // queued with it, or else the rest of its group.
            std::string path = queue_path(q[pos]);
            int end = pos + 1;
            auto same_group = [&](int i) { return q[i].group == q[pos].group; };
            while (end < n && same_group(end) && queue_path(q[end]) == path) ++end;
            bool file_block = end > pos + 1 || (pos > 0 && same_group(pos - 1) && queue_path(q[pos - 1]) == path);
            if (!file_block && q[pos].group)
                while (end < n && same_group(end)) ++end;
            at = end;
        }
    }
    q.insert(q.begin() + at, items.begin(), items.end());
    db_.set_queue(q);
    prepare_next(pos);
    return items.size();
}

long Player::new_group() {
    for (auto& q : db_.queue()) last_group_ = std::max(last_group_, q.group);
    return ++last_group_;
}

std::vector<QueueItem> Player::folder_items(const std::string& folder, int* left_out) {
    return group_items(files_under(folder), folder, kFolderIndexSeconds, left_out);
}

std::vector<QueueItem> Player::folder_items(const std::string& folder, const std::vector<std::string>& files, int* left_out) {
    return group_items(files, folder, kFolderIndexSeconds, left_out);
}

std::vector<QueueItem> Player::group_items(const std::vector<std::string>& files, const std::string& folder,
                                           double seconds, int* left_out) {
    if (left_out) *left_out = 0;
    std::vector<QueueItem> out;
    new_group();
    double give_up = monotonic_seconds() + seconds;
    std::string dir;
    std::map<std::string, FileStats> stats;
    for (auto& f : files) {
        std::string d = f.substr(0, f.find_last_of('/'));
        if (d != dir) {
            dir = d;
            stats = db_.folder_stats(d);
        }
        auto known = stats.find(f);
        bool indexed = known != stats.end();
        if (out.size() >= kMaxFolderTunes || (!indexed && monotonic_seconds() > give_up)) {
            if (left_out) ++*left_out;
            continue;
        }
        if (!indexed && !scanner_.index_file(f)) continue;
        auto rows = db_.subsongs_for_path(f);
        if (rows.empty()) continue;
        if (!indexed) {  // for the count of tunes to take
            stats = db_.folder_stats(d);
            known = stats.find(f);
        }
        if (known != stats.end() && known->second.guessed) {
            int wanted = db_.default_subsong(rows[0].track_id);
            rows = {rows[std::min<size_t>(static_cast<size_t>(std::max(0, wanted)), rows.size() - 1)]};
        }
        if (db_.is_hidden(rows[0].id)) continue;  // hidden files are never queued
        for (auto& r : rows) {
            QueueItem item;
            item.id = r.id;
            item.group = last_group_;
            item.folder = folder;
            out.push_back(item);
        }
    }
    return out;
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
        if (!db_.is_hidden(e.first) && start(e.first, e.second)) return true;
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
    if (paused_) open_audio();  // it closes after a while of nothing playing
    paused_ = !paused_;
}

void Player::stop() {
    std::lock_guard<std::mutex> lock(mu_);
    current_.reset();
    clear_snapshots();
}

bool Player::next() {
    if (shuffler_) return next_shuffle();
    if (play_queue_index(db_.queue_position() + 1)) return true;
    stop();
    return false;
}

std::string Player::queue_path(const QueueItem& item) {
    std::string path;
    int sub;
    return db_.resolve(item.id, path, sub) ? path : "";
}

bool Player::next_song() {
    if (shuffler_) return next_shuffle();
    auto q = db_.queue();
    int i = db_.queue_position() + 1;
    if (has_subsongs())
        while (i > 0 && i < static_cast<int>(q.size()) && queue_path(q[i]) == current_->path) ++i;
    return play_queue_index(i);
}

bool Player::previous_song() {
    if ((current_ && position() > 3.0) || shuffler_) {
        seek(0);
        return true;
    }
    auto q = db_.queue();
    int i = std::min(db_.queue_position(), static_cast<int>(q.size())) - 1;
    if (has_subsongs())
        while (i >= 0 && queue_path(q[i]) == current_->path) --i;
    for (; i >= 0; --i) {
        std::string path = queue_path(q[i]);
        if (path.empty() || q[i].off || db_.is_hidden(q[i].id)) continue;
        // Its first subsong, when the queue has them in a row.
        while (i > 0 && q[i].group && q[i - 1].group == q[i].group && queue_path(q[i - 1]) == path) --i;
        std::string file;
        int sub;
        if (db_.resolve(q[i].id, file, sub) && start(file, sub)) {
            db_.set_queue_position(i);
            prepare_next(i);
            return true;
        }
    }
    return false;
}

void Player::prepare_next(int pos) {
    if (!current_ || family_of(current_->path) == Family::Uade) return;  // its helper carries on to the next one
    auto q = db_.queue();
    for (int i = pos + 1; i < static_cast<int>(q.size()); ++i) {
        if (q[i].off || db_.is_hidden(q[i].id)) continue;
        if (family_of(queue_path(q[i])) == Family::Uade) uade_prepare();
        else uade_release();
        return;
    }
    uade_release();
}

void Player::seek(double seconds) {
    std::lock_guard<std::mutex> lock(mu_);
    if (!current_) return;
    current_->song->seek(seconds);
    clear_snapshots();
    ended_ = false;
}

bool Player::step_rows(int delta) {
    std::lock_guard<std::mutex> lock(mu_);
    // Steps close together (a held stick) go on from the last row stepped to.
    bool again = scrub_budget_ >= 0 && monotonic_seconds() - scrub_step_at_ < 0.45;
    if (!current_ || !current_->song->step_rows(delta, again)) return false;
    clear_snapshots();
    scrub_budget_ = rate_ * 9 / 100;  // 90 ms of the row stepped to
    scrub_step_at_ = monotonic_seconds();
    ended_ = false;
    return true;
}

void Player::set_tempo_factor(double factor) {
    std::lock_guard<std::mutex> lock(mu_);
    if (current_) current_->song->set_tempo_factor(factor);
}

double Player::tempo_bpm() {
    std::lock_guard<std::mutex> lock(mu_);
    return current_ ? current_->song->tempo_bpm() : 0;
}

bool Player::select_subsong(int index) {
    if (!current_ || index < 0 || index >= current_->song->subsong_count) return false;
    std::string path = current_->path;
    bool ok = start(path, index);
    if (ok && !shuffler_ && current_->subsong_id) {
        auto q = db_.queue();
        int pos = db_.queue_position();
        if (pos >= 0 && pos < static_cast<int>(q.size())) {
            // In a group that has this subsong too, move there instead.
            auto same = [&](int i) { return i >= 0 && i < static_cast<int>(q.size()) && q[pos].group && q[i].group == q[pos].group; };
            for (int step : {1, -1})
                for (int i = pos; same(i); i += step)
                    if (q[i].id == current_->subsong_id) {
                        db_.set_queue_position(i);
                        return ok;
                    }
            q[pos].id = current_->subsong_id;
            db_.set_queue(q);
        }
    }
    return ok;
}

int Player::loop_plays() {
    std::lock_guard<std::mutex> lock(mu_);
    if (!current_ || !current_->song->loop_adjustable()) return 0;
    return current_->song->loop_plays;
}

void Player::set_loop_plays(int passes) {
    std::lock_guard<std::mutex> lock(mu_);
    if (current_) current_->song->set_loop_plays(passes);
}

void Player::set_rating(int rating) {
    if (current_ && current_->subsong_id) db_.set_rating(current_->subsong_id, rating);
}

int Player::rating() {
    SubsongRow r;
    if (current_ && current_->subsong_id && db_.subsong(current_->subsong_id, r)) return r.rating;
    return 0;
}

// On the Brick Pro the powered sound output picks up faint blips from the
// board when the processor gets busy, though the app sends only silence. So it
// is closed after 10 s of nothing playing (Tianyu's choice), and opens again
// with the next tune. Not while recording a video, which takes its sound.
void Player::close_idle_audio() {
    bool playing = current_ && !paused_ && !ended_;
    double now = monotonic_seconds();
    if (playing || recorder_.load() || !audio_open_) {
        idle_since_ = now;
        return;
    }
    if (now - idle_since_ < 10) return;
    out_->stop();
    audio_open_ = false;
    fprintf(stderr, "audio: output closed, nothing playing\n");
}

void Player::update() {
    close_idle_audio();
    if (!current_) return;
    double pos;
    {
        // The audio thread holds the lock while it renders. Look again next
        // frame rather than wait for it.
        std::unique_lock<std::mutex> lock(mu_, std::try_to_lock);
        if (!lock.owns_lock()) return;
        pos = current_->song->position();
    }
    if (!counted_ && current_->subsong_id && (ended_ || pos >= play_count_seconds)) {
        db_.record_play(current_->subsong_id);
        counted_ = true;
    }
    if (ended_) next();
}

}  // namespace tp
