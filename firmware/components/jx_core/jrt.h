// JRT1 ringtone text format - parser (pure C++, no ESP-IDF includes; host-testable).
//
// FORMAT
//   Optional header line (first non-comment line):
//     JRT1 name="Dawn" tempo=112 wave=tri env=pad
//       name   display name (max 23 chars, quote it if it has spaces)
//       tempo  quarter notes per minute, 30..300 (default 120)
//       wave   sq | tri | sin | saw | pls (25% pulse)          (default tri)
//       env    pluck | pad | bell | organ  (envelope preset)   (default: pluck for sq/saw/pls, pad for tri/sin)
//   Then notes, separated by spaces/newlines (a '|' is ignored, so you can draw bar lines):
//     C5/8 E5/8 G5/4. r/8 C6/2 F#4/4~ F#4/8
//       note  A..G (any case), optional '#' or 'b', optional octave digit 0-9 (C4 = middle C = MIDI 60).
//             'r' is a rest. Octave omitted = same octave as the previous note (starts at 5).
//       /dur  1,2,4,8,16,32 (whole..32nd). Omitted = previous duration (starts at 4).
//       .     dotted (1.5x); '..' double dotted (1.75x)
//       ~     tie: glue this note to the next note if it has the same pitch (suffix, or a lone "~" token)
//   Lines starting with '#' are comments. Bad tokens are skipped, never fatal.
#pragma once
#include <stdint.h>
#include <stddef.h>

namespace jx::jrt {

enum Wave : uint8_t { Square = 0, Triangle, Sine, Saw, Pulse25 };
enum Env : uint8_t { EnvAuto = 0, Pluck, Pad, Bell, Organ };

constexpr int kTicksPerWhole = 192;  // 1/32 dotted = 9, 1/32 = 6 (all integer)

struct Note {
    uint8_t midi;    // 0 = rest
    uint8_t flags;   // bit0: tied to next (internal)
    uint16_t ticks;  // duration in 1/192 whole notes
};

struct Song {
    char name[24];
    uint16_t tempo;
    Wave wave;
    Env env;
    int count;       // notes written
    int skipped;     // bad tokens skipped
    bool truncated;  // buffer full
    bool has_header;
};

// Parse into caller's buffer (cap notes). Never fails; returns song->count.
int parse(const char *text, size_t len, Song *song, Note *buf, int cap);

// Duration in ms at the song's tempo.
uint32_t ticks_to_ms(uint32_t ticks, uint16_t tempo);

// Built-in ringtones (JRT strings compiled in).
struct Builtin { const char *key; const char *text; };
int builtin_count();
const Builtin &builtin(int i);
const Builtin *builtin_find(const char *key);

}  // namespace jx::jrt
