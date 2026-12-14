// Flipper Zero ".ir" remote files (the format of Flipper-IRDB) read from the microSD card. Platform-free.
// Read only: nothing here ever writes or deletes a file.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include "jx_lab.h"

namespace jx::lab::irfile {

constexpr int kMaxButtons = 80;       // more are skipped (and counted)
constexpr size_t kMaxRaw = 8192;      // raw timings for the whole file (16 KB of RAM)

struct Button {
    char name[24];
    uint16_t key;                     // standard key id (irdb::Key) or 0xFFFF when the name is not a standard one
    IrSignal sig;                     // sig.raw points into Remote::raw
};

struct Remote {
    Button *btn = nullptr;            // heap
    uint16_t *raw = nullptr;          // heap
    int n = 0;
    int skipped = 0;                  // buttons not loaded: unknown protocol, bad numbers, or over the limits
    size_t raw_n = 0;
    ~Remote() { clear(); }
    void clear();
    int find(int key) const;          // button index for a standard key, -1 if none (Power falls back to On / Off)
};

// Loads a file. false + a short reason in err (cap >= 48) when it is not a Flipper IR file or nothing could be read.
bool load(const char *path, Remote *out, char *err, size_t errcap);
bool load_file(FILE *f, Remote *out, char *err, size_t errcap);  // same, from an open file (always closes it)

// Maps a Flipper button name ("Vol_up", "CH+", "Source" ...) to a standard key id, 0xFFFF if none.
uint16_t key_from_name(const char *name);

}  // namespace jx::lab::irfile
