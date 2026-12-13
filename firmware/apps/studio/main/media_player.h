// STUDIO Media: the player state shared by the library and the now-playing screen (one singleton).
// It owns the queue (the audio files of one folder), shuffle / repeat, the tags of the current track, auto-advance,
// error handling and the saved resume point. Platform-free (no ESP-IDF, no FreeRTOS), so it builds in the simulator.
#pragma once
#include <memory>
#include <stddef.h>
#include <stdint.h>
#include "jx_core.h"

namespace studio::mplayer {

constexpr int kMaxEntries = 500;                       // library cap ("first 500 shown")
constexpr size_t kPathCap = jx::sound::kMaxPath;       // longest path the music API takes (incl. NUL)

// One folder of the card, held as a compact pool: per entry one flag byte (1 = folder) + the name + NUL, plus a
// uint16 offset table sorted folders first, then case-insensitive "natural" name order. No per-entry allocation.
struct Dir {
    char path[kPathCap + 64];     // "/sd/music"
    char *pool = nullptr;
    uint16_t *off = nullptr;
    int n = 0, nfolders = 0;
    bool ok = false;              // false: the folder could not be read
    bool truncated = false;       // more entries than the cap / the pool: "first N shown"
    Dir() { path[0] = 0; }
    ~Dir();
    Dir(const Dir &) = delete;
    Dir &operator=(const Dir &) = delete;
    const char *name(int i) const { return pool + off[i] + 1; }
    bool is_dir(int i) const { return pool[off[i]] == 1; }
    int nfiles() const { return n - nfolders; }
    int find(const char *name) const;  // entry index by exact name, -1 if absent
    static std::shared_ptr<Dir> scan(const char *path);
};

// "m:ss" or "h:mm:ss" (>= 1 hour); ms = 0xFFFFFFFF or unknown -> "--:--" is the caller's job.
void fmt_time(char *out, size_t cap, uint32_t ms);
// File name without its extension ("a.mp3" -> "a"), copied.
void strip_ext(const char *name, char *out, size_t cap);

enum class Disp : uint8_t { None, Loading, Playing, Paused, Stopped, Finished, Error };
enum class Repeat : uint8_t { Off, All, One };

class Player {
public:
    Player();

    // ---- state for the screens
    bool has_track() const { return ph_ != Ph::None; }
    Disp disp() const;
    const std::shared_ptr<Dir> &dir() const { return dir_; }
    int cur_entry() const { return cur_; }                 // entry index in dir(), -1 none
    const char *title() const { return title_; }           // tag title or file name
    const char *artist() const { return artist_; }
    const char *album() const { return album_; }
    uint32_t pos_ms() const { return info_.pos_ms; }
    uint32_t len_ms() const { return info_.len_ms; }
    int volume() const { return vol_; }
    bool shuffle() const { return shuffle_; }
    Repeat repeat() const { return rep_; }
    bool gave_up() const { return gave_up_; }              // stopped after 3 errors in a row
    int queue_size() const { return nq_; }
    int queue_pos() const { return qpos_; }
    // Saved resume point (settings), valid when nothing is loaded.
    bool resume_available() const { return rs_valid_; }
    const char *resume_title() const { return rs_title_; }
    uint32_t resume_pos_ms() const { return rs_pos_; }

    // ---- commands
    // Plays entry `entry` (a file) of `d`; the queue becomes the files of that folder.
    void play_entry(const std::shared_ptr<Dir> &d, int entry, uint32_t start_ms = 0);
    bool resume_saved();          // loads the saved folder/track; false (and the saved point is dropped) if gone
    void toggle();                // play / pause (restarts a stopped track)
    void seek_rel(int32_t delta_ms);
    void next();
    void prev();
    void volume_delta(int d);
    void toggle_shuffle();
    void cycle_repeat();
    void stop();                  // stops the sound and forgets the queue (the resume point stays)

    // Per frame (any screen on top calls it; also media_service()). dt in ms. True when something visible changed.
    bool tick(uint32_t dt_ms);
    // Writes the resume point + preferences now.
    void save();                  // folder + file + title + position
    void save_pos();              // only the position (the 5 s timer)
    // The app closes: free the queue unless music is still going.
    void leave();
    void ui_open(bool open) { ui_ += open ? 1 : -1; }

private:
    enum class Ph : uint8_t { None, Active, ErrShow, Stopped };
    void build_order(int first_entry);
    void reshuffle(int avoid_entry);
    void go_queue(int qpos, uint32_t start_ms);
    void start_track(uint32_t start_ms);
    bool advance(bool autoplay);
    void finish();                // the queue ended
    void set_hold(bool on);
    void load_resume();
    void on_ended();
    void release();
    uint32_t rnd();

    std::shared_ptr<Dir> dir_;
    uint16_t *order_ = nullptr;
    int nq_ = 0, qpos_ = 0, cur_ = -1;
    Ph ph_ = Ph::None;
    bool finished_ = false, gave_up_ = false;
    jx::sound::MusicInfo info_{};
    char path_[kPathCap] = {};
    char title_[96] = {}, artist_[64] = {}, album_[64] = {};
    int vol_ = 60;
    bool shuffle_ = false;
    Repeat rep_ = Repeat::Off;
    uint32_t grace_ = 0, err_ms_ = 0, paused_ms_ = 0, save_ms_ = 0, prefs_ms_ = 0, last_pos_ = 0, resume_ms_ = 0;
    bool prefs_dirty_ = false;
    int errors_ = 0;
    int ui_ = 0;                  // open Media screens (the queue is freed when music ends with none open)
    bool held_ = false;
    uint32_t seed_ = 0x9E3779B9u;
    uint32_t shown_pos_ = 0xFFFFFFFFu;
    Disp shown_disp_ = Disp::None;
    int shown_cur_ = -2;
    // cached resume point
    bool rs_valid_ = false;
    char rs_title_[96] = {};
    uint32_t rs_pos_ = 0;
};

Player &player();                 // the singleton

// Plays the audio file at a full path; the queue = the audio files of its folder (used by the Files app).
bool play_file(const char *path);

}  // namespace studio::mplayer
