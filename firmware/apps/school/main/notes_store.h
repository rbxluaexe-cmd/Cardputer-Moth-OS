// Notes storage layer: one UTF-8 .txt file per note in /data/notes (and /sd/janus/notes when a card is
// present). File names are stable ids ("n0001.txt", never reused); the title is the first non-empty line.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <time.h>

namespace school::notes {

constexpr size_t kMaxBytes = 16384;               // largest note we edit
constexpr const char *kDir = "/data/notes";
constexpr const char *kSdDir = "/sd/janus/notes";
constexpr int kMaxInternal = 72, kMaxSd = 32;     // list capacity (newest are kept when there are more)

struct Info {
    char file[20];     // file name inside its folder
    char title[40];
    char snip[48];     // first words of the body, whitespace collapsed
    uint32_t mtime;    // UTC seconds (0 / tiny when the clock was never set)
    uint8_t sd;        // 1 = lives on the microSD card
};

// Full path of a note.
void path_of(const Info &n, char *out, size_t cap);
void path_of(bool sd, const char *file, char *out, size_t cap);

// Scans both folders. `out` must hold kMaxInternal + kMaxSd entries; internal notes come first, each group newest
// first. The SD group is empty when there is no card or no folder. Returns total, fills the two counts.
int scan(Info *out, int *n_internal, int *n_sd);

// Builds title / snippet from the first bytes of a note.
void summarize(const char *head, size_t n, Info &out);

// A fresh file name that was never used ("n0007.txt"); `sd` picks the folder that must not contain it.
bool new_name(bool sd, char *out, size_t cap);

// "Today 14:02", "Yesterday", "3 Dec", "3 Dec 25"; empty when the time is unknown.
void format_when(uint32_t mtime, char *out, size_t cap);

// Change tracking: editors bump this when a note was written/removed so lists know to rescan and the
// home subtitle recounts.
uint32_t change_seq();
void bump();

// Home subtitle support
int cached_count();                // internal notes; rescans the folder (names only) at most once a minute

}  // namespace school::notes
