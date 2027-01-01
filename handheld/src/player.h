// Playback control: the queue, random play, play counting, and the snapshots
// the Now Playing screen draws. A port of trackerpals/player.py.
//
// The audio thread calls fill(); everything else runs on the UI thread. A lock
// keeps them from touching the current song at the same time.
#pragma once

#include <atomic>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "audio_out.h"
#include "db.h"
#include "engines.h"
#include "library.h"

namespace tp {

struct Snapshot {
    double audible_at = 0;  // monotonic seconds when this audio reaches the speaker
    double position = 0;
    std::vector<float> levels;
    float master = 0;
    bool has_pattern = false;
    PatternWindow pattern;
    bool has_notes = false;
    std::vector<std::string> notes;
    std::vector<float> wave;  // mono mix, -1..1, for the oscilloscope
};

// The sound reaching the speaker now, for the visualizer.
struct AudioView {
    std::vector<float> left, right;  // -1..1, newest last
    std::vector<float> levels;       // one per channel, 0..1
    std::vector<float> pitches;      // each channel's last note: 0 lowest, 1 highest
};

struct NowPlaying {
    std::string path;
    int subsong = 0;
    long subsong_id = 0;
    std::unique_ptr<Song> song;
};

class Player {
public:
    Player(Database& db, Scanner& scanner, AudioOut* out, int sample_rate, int block);
    ~Player();

    // what the UI reads (UI thread)
    bool has_current() const { return current_ != nullptr; }
    const NowPlaying* current() const { return current_.get(); }
    bool paused() const { return paused_; }
    bool playing() const { return current_ && !paused_ && !ended_; }
    bool shuffling() const { return shuffler_ != nullptr; }
    std::string shuffle_folder() const { return shuffler_ ? shuffler_->folder() : ""; }
    bool snapshot(Snapshot& out);  // newest snapshot that should be audible by now
    double position();
    // Sound is only kept for audio_view() between these two calls.
    void start_view();
    void stop_view();
    void audio_view(AudioView& out, int frames);
    const std::string& error() const { return error_; }
    void clear_error() { error_.clear(); }
    AudioOut& output() { return *out_; }

    // starting playback
    // Plays one tune picked in the browser and queues the rest of its folder
    // around it as one group. `files` is the folder as listed there; subsong -1
    // is the file's default one.
    bool play_from(const std::string& path, int subsong, const std::string& folder,
                   const std::vector<std::string>& files, int* left_out = nullptr);
    // Files that are missing or hidden are passed over, in the direction of `step`.
    bool play_queue_index(int index, int step = 1);
    void enqueue(const std::vector<QueueItem>& items, bool next_up);
    // Puts tunes after the one playing and plays from the one at `start`. What
    // was coming up, also the rest of a group, follows them.
    bool play_items(const std::vector<QueueItem>& items, size_t start = 0);
    // A playlist as one queue group.
    std::vector<QueueItem> playlist_group(const std::string& name, const std::vector<long>& ids);
    std::vector<QueueItem> playlist_group(const std::string& name, const std::vector<QueueItem>& entries);
    // Play next: right after the tune playing. Play last: at the end of the
    // block playing, which is the other subsongs of its file queued with it,
    // or else the rest of its group. Groups in `items` get new numbers.
    // End: at the very end of the queue.
    enum class Where { Next, Last, End };
    // Hidden files are left out. Returns how many tunes went in.
    size_t add_to_queue(std::vector<QueueItem> items, Where where);
    // Every tune under a folder or zip, as one queue group. Files that aren't
    // indexed yet are indexed, but only for a few seconds; `left_out` counts the rest.
    std::vector<QueueItem> folder_items(const std::string& folder, int* left_out = nullptr);
    // The same with the files in the order given.
    std::vector<QueueItem> folder_items(const std::string& folder, const std::vector<std::string>& files, int* left_out);
    std::vector<long> ids_for(const std::vector<std::pair<std::string, int>>& items);  // subsong -1 = all
    void clear_queue();
    bool start_shuffle(const std::string& folder);
    void stop_shuffle() { shuffler_.reset(); }

    // transport
    void toggle_pause();
    void stop();
    bool next();  // the next queue entry, which may be another subsong of the same file
    // To another file in the queue, at its first queued subsong. previous_song()
    // goes back to the start instead once a tune has played for 3 seconds.
    // When there is none they return false, and next_song() changes nothing.
    bool next_song();
    bool previous_song();
    bool has_subsongs() const { return current_ && current_->song->subsong_count > 1; }
    void seek(double seconds);
    // The scrubber: rows forward or back, and the speed (1 = as written).
    bool step_rows(int delta);
    // After a scrubber step only a moment of the new row is heard, then the
    // tune holds there until the next step; let go, it plays on.
    void end_scrub_step() { scrub_budget_ = -1; }
    void set_tempo_factor(double factor);
    double tempo_bpm();
    bool select_subsong(int index);
    void set_rating(int rating);
    // This tune's looped part: how often it plays in all (0 = it has none that
    // can change), and a change that lasts until another tune starts.
    int loop_plays();
    void set_loop_plays(int passes);
    int rating();

    // once per UI frame: counts plays and moves on when a track ends
    void update();

    double play_count_seconds = 30;
    double visual_delay = 0;

    // Video capture: gets a copy of every block of sound made.
    void set_recorder(class Recorder* r) {
        if (r) open_audio();  // for the sound, even if nothing plays yet
        recorder_ = r;
    }
    int sample_rate() const { return rate_; }
    double audio_delay() const { return latency_ + visual_delay; }

private:
    bool open_audio();
    bool audio_open_ = false;
    double idle_since_ = 0;
    void close_idle_audio();
    void fill(int16_t* out, int frames);
    bool start(const std::string& path, int subsong);
    std::vector<QueueItem> group_items(const std::vector<std::string>& files, const std::string& folder, double seconds,
                                       int* left_out);
    int place(std::vector<QueueItem> items);
    void renumber(std::vector<QueueItem>& items);
    bool next_shuffle();
public:
    long new_group();
private:
    std::string queue_path(const QueueItem& item);
    // Starts UADE's helper ahead of a UADE tune that comes next, or stops the spare.
    void prepare_next(int pos);
    long subsong_id_for(const std::string& path, int subsong);

    Database& db_;
    Scanner& scanner_;
    std::unique_ptr<AudioOut> out_;
    int rate_, block_;
    double latency_;
    std::atomic<class Recorder*> recorder_{nullptr};
    std::atomic<int> scrub_budget_{-1};  // frames still to play after a step; -1: play on
    double scrub_step_at_ = 0;           // when the last step came, under mu_
    long last_group_ = 0;

    std::mutex mu_;
    std::unique_ptr<NowPlaying> current_;
    std::atomic<bool> paused_{false}, ended_{false};
    bool counted_ = false;
    std::unique_ptr<Shuffler> shuffler_;
    std::string error_;
    // What the picture is drawn from. Its own lock (taken after mu_), so the UI
    // never waits for a slow engine that is rendering.
    std::mutex view_mu_;
    std::deque<Snapshot> snaps_;
    std::vector<float> levels_scratch_;

    struct ChannelState {
        double at = 0;
        std::vector<float> levels, pitches;
    };
    void record_channels(const Snapshot& s);
    void clear_snapshots();
    void record(const int16_t* out, int frames, double audible_at);
    double clock_ = 0;           // audio thread only: when its next block is heard
    bool viewing_ = false;
    std::vector<int16_t> ring_;  // stereo
    long long ring_end_ = 0;     // frames written so far
    double ring_time_ = 0;       // when frame ring_end_ is heard
    std::deque<ChannelState> states_;
    std::vector<float> pitches_;  // audio thread only
};

double monotonic_seconds();

}  // namespace tp
