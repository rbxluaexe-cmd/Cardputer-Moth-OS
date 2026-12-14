// Remote app: shared pieces (the remote being used, saved remotes, screens).
#pragma once
#include <stdint.h>
#include "jx_irdb.h"
#include "jx_irfile.h"
#include "jx_ui.h"
#include "jx_widgets.h"

namespace studio::remote {

constexpr const char *kDir = "/sd/janus/remotes";   // Flipper .ir files the user copies there (read only)
constexpr int kSaved = 8;                            // "My remotes" slots (NVS keys rm0..rm7)

// The remote a pad screen sends from: a database remote or a card file (owned).
struct Source {
    int set = -1;                                    // database remote
    jx::lab::irfile::Remote *file = nullptr;         // or a loaded .ir file
    char title[44] = {};                             // "Samsung AA59-00602A"
    char saved[96] = {};                             // how it is stored in "My remotes" ("d|0|Samsung|AA59" / "f|/sd/..")
    ~Source();
    int count() const;                               // all buttons
    const char *name(int i) const;
    uint16_t key(int i) const;                       // standard key id or 0xFFFF
    bool at(int i, jx::lab::IrSignal *s) const;
    int find(int key) const;                         // button index of a standard key, -1 if missing
    int find_name(const char *name) const;           // button index by its shown name, -1 if missing
};

// Macro recording: a pad given a Recorder adds every button it sends (not the repeats of a held key).
struct Recorder {
    virtual ~Recorder() = default;
    virtual bool add(const char *saved, const char *button) = 0;  // false when the macro is full
    virtual int count() const = 0;
};

Source *source_db(int set);                          // nullptr on a bad index
Source *source_file(const char *path, char *err, size_t errcap);
Source *source_saved(const char *saved, char *err, size_t errcap);

// "My remotes" (NVS). Slots hold the Source::saved string; "" = empty.
int saved_get(int slot, char *out, size_t cap);
bool saved_add(const char *s);                       // false when full (an existing entry is not added twice)
void saved_remove(int slot);
void saved_label(const char *s, char *out, size_t cap);

// One IR send with a short status text for the screen ("Sent Power", "IR transmitter failed").
bool send(const jx::lab::IrSignal &s, const char *what, bool held, char *msg, size_t cap);
void release();                                      // frees the IR transmitter (when the app closes)

jx::ui::Screen *make_pad(Source *src, Recorder *rec = nullptr);  // takes ownership of src (not of rec)
jx::ui::Screen *make_scan();                         // Find my TV
jx::ui::Screen *make_universal();                    // every code of a button, one after the other
jx::ui::Screen *make_brands(int cat);                // brand list -> remote list -> pad
jx::ui::Screen *make_card();                         // .ir files on the card
jx::ui::Screen *make_roku();                         // Roku players and TVs over Wi-Fi
jx::ui::Screen *make_macros();                       // saved button sequences

// Small shared drawing: a button cell, the key-hint footer.
void cell(jx::Canvas &c, int x, int y, int w, int h, const char *label, bool sel, bool hot, bool off);
constexpr int kFootY = 104;

}  // namespace studio::remote
