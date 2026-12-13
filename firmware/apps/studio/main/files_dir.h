// STUDIO Files: one folder held as a compact pool (no per-entry allocation) + small formatting / name helpers.
// Platform-free (no ESP-IDF, no FreeRTOS), so it builds in the simulator.
#pragma once
#include <memory>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

namespace studio::files {

constexpr int kMaxEntries = 500;       // "first 500 shown"
constexpr size_t kPathCap = 384;       // longest folder path we browse (incl. NUL)

enum class Kind : uint8_t { Folder, Audio, Text, Other };
Kind kind_of(const char *name);         // by extension (".mp3 .wav" audio; ".txt .md .csv ..." text)
const char *type_label(const char *name, bool is_dir, char *buf, size_t cap);  // "Folder", "MP3 audio", "TXT file"...

// A folder: per entry one record in the pool [flag 1 = folder][size u32][mtime u32][name NUL], and a uint16 offset
// table sorted folders first, then case-insensitive natural order ("file 2" before "file 10").
struct Dir {
    char path[kPathCap] = {};
    char *pool = nullptr;
    uint16_t *off = nullptr;
    int n = 0, nfolders = 0;
    bool ok = false;                    // false: the folder could not be read
    bool truncated = false;             // more entries than the cap / the pool
    ~Dir();
    Dir() = default;
    Dir(const Dir &) = delete;
    Dir &operator=(const Dir &) = delete;
    const char *name(int i) const { return pool + off[i] + 9; }
    bool is_dir(int i) const { return pool[off[i]] == 1; }
    uint32_t size(int i) const;
    time_t mtime(int i) const;
    int find(const char *nm) const;     // by exact name, -1 if absent
    static std::unique_ptr<Dir> scan(const char *path);
};

// "812 B", "12.3 KB", "1.4 MB", "28.2 GB" (powers of 1024).
void fmt_size(char *out, size_t cap, uint64_t bytes);
// "14 Dec 2026 10:05"; false (out = "") when the stamp is not a real date (FAT default 1980, never set).
bool fmt_stamp(char *out, size_t cap, time_t t);
// Natural, case-insensitive compare (digit runs by value).
int nat_cmp(const char *a, const char *b);
bool ci_eq(const char *a, const char *b);
// A name the user typed for a new file / folder: trimmed copy in `out`; returns nullptr when fine, else a short
// reason for a toast ("A name cannot be empty", ...).
const char *check_name(const char *typed, char *out, size_t cap);

}  // namespace studio::files
