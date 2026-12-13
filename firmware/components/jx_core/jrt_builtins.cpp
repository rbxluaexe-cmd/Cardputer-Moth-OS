// Original built-in ringtones (JRT1). All melodies composed for JANUS.
#include "jrt.h"
#include <string.h>

namespace jx::jrt {

static const Builtin kBuiltins[] = {
    // Gentle, school-friendly: slow rising pentatonic, soft triangle with a slow attack.
    {"dawn",
     "JRT1 name=\"Dawn\" tempo=72 wave=tri env=pad\n"
     "G4/4 C5/4 E5/2  D5/4 G4/4 B4/2  E5/4 G5/4 C6/2. r/4\n"
     "A5/4 G5/4 E5/4 D5/4  C5/1 r/2\n"},
    // Clean bell, sine, four-note figure answered by a lower one.
    {"chime",
     "JRT1 name=\"Chime\" tempo=100 wave=sin env=bell\n"
     "C6/8 G5/8 E5/8 G5/8 C6/4 r/8 D6/8 A5/8 F5/8 A5/8 D6/2 r/4\n"
     "E6/8 B5/8 G5/8 B5/8 E6/2 r/2\n"},
    // Bold: driving square eighth-note riff in A minor.
    {"pulse",
     "JRT1 name=\"Pulse\" tempo=136 wave=sq env=pluck\n"
     "A4/8 A4/8 E5/8 A4/8 A5/8 A4/8 E5/8 A4/8  C5/8 C5/8 G5/8 C5/8 C6/8 C5/8 G5/8 C5/8\n"
     "G4/8 G4/8 D5/8 G4/8 G5/8 G4/8 D5/8 G4/8  F4/8 F4/8 C5/8 F4/8 E5/4 r/8 E5/8\n"},
    // Sine chirps, quick and high, with pauses.
    {"birds",
     "JRT1 name=\"Birds\" tempo=150 wave=sin env=pluck\n"
     "r/8 G6/32 B6/32 G6/32 B6/32 D7/16 r/4  E6/32 G6/32 E6/32 A6/16 r/8 C7/16 B6/16 r/4\n"
     "D6/32 F#6/32 A6/32 D7/16 r/8 B6/32 A6/32 G6/16 r/2\n"},
    // Chiptune arpeggios on a square wave.
    {"retro",
     "JRT1 name=\"Retro\" tempo=150 wave=sq env=pluck\n"
     "C5/16 E5/16 G5/16 C6/16 G5/16 E5/16 C5/16 r/16  A4/16 C5/16 E5/16 A5/16 E5/16 C5/16 A4/16 r/16\n"
     "F4/16 A4/16 C5/16 F5/16 C5/16 A4/16 F4/16 r/16  G4/16 B4/16 D5/16 G5/16 B5/8 r/8\n"},
    // Building scale: gets louder in feel by climbing, soft triangle; good for wake-up ramps.
    {"rise",
     "JRT1 name=\"Rise\" tempo=104 wave=tri env=pad\n"
     "C4/4 D4/4 E4/4 G4/4  A4/4 C5/4 D5/4 E5/4  G5/4 A5/4 C6/4 D6/4  E6/2. r/4\n"},
    // Very gentle lullaby-like sine melody.
    {"soft",
     "JRT1 name=\"Soft\" tempo=66 wave=sin env=pad\n"
     "E5/2 G5/4 E5/4 D5/2. r/4  C5/2 D5/4 E5/4 G5/1 r/2\n"},
    // Alarm siren: alternating two tones, hard square with organ envelope.
    {"siren",
     "JRT1 name=\"Siren\" tempo=120 wave=sq env=organ\n"
     "B5/4 F5/4 B5/4 F5/4 B5/4 F5/4 B5/4 F5/4  C6/8 G5/8 C6/8 G5/8 C6/8 G5/8 C6/8 G5/8 r/8\n"},
    // Slow swell, calm sine waves for a lazy morning.
    {"ocean",
     "JRT1 name=\"Ocean\" tempo=60 wave=sin env=pad\n"
     "D5/2 A4/2 F5/2 D5/2  E5/2 B4/2 G5/1 r/2\n"},
    // Bold neon saw lead with a syncopated hook.
    {"neon",
     "JRT1 name=\"Neon\" tempo=124 wave=saw env=pluck\n"
     "E5/8 E5/8 r/8 G5/8 E5/8 r/8 D5/8 r/8  C5/8 C5/8 r/8 E5/8 C5/8 r/8 B4/4\n"
     "A4/8 A4/8 r/8 C5/8 A4/8 r/8 G4/8 r/8  B4/8 D5/8 G5/8 B5/4. r/4\n"},
};

int builtin_count() { return (int)(sizeof kBuiltins / sizeof kBuiltins[0]); }
const Builtin &builtin(int i) { return kBuiltins[i]; }
const Builtin *builtin_find(const char *key)
{
    if (!key) return nullptr;
    if (!strncmp(key, "built-in:", 9)) key += 9;
    for (const auto &b : kBuiltins)
        if (!strcmp(b.key, key)) return &b;
    return nullptr;
}

}  // namespace jx::jrt
