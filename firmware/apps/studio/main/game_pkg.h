// STUDIO games on the card: /sd/janus/games/<folder>/game.json + scene(s) + bytecode (docs/dev/PHASE6_BRIEF.md).
//   {"name","author","version":1,"start":"<scene>","script":"main.luac","scenes":[...],
//    "files":{"main.luac":"<crc32 hex8>","<scene>.j3d":"<crc32 hex8>",...}}
// A game whose files are missing or whose CRC-32 (zlib) does not match is refused.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "game_rt.h"

namespace studio::game {

constexpr const char *kGamesDir = "/sd/janus/games";
constexpr const char *kCodeDir = "/sd/janus/code";
constexpr int kMaxGames = 32;
constexpr int kMaxFiles = 16;   // main.luac + up to 8 modules + scenes

struct GameEntry {
    char folder[40];
    char name[40];
    char author[24];   // "" if none; "damaged" if game.json cannot be read
    bool broken;
};

struct Package {
    char name[48], author[32], start[40], script[48], sprites[48];
    bool sensors, coroutines, microbit, scratch;
    int version;
    struct File {
        char name[48];
        uint32_t crc;
    } files[kMaxFiles];
    int nfiles;
};

// Lists the games (sorted by name). Returns the count; -1 if the card is missing.
int scan_games(GameEntry *out, int max);
// Parses game.json text. false + why on anything the runtime cannot use.
bool parse_game_json(const char *text, size_t n, Package &p, char *why, size_t cap);
// game.json -> checked package (every file present, CRC ok) -> Launch. false + why ("damaged" reasons).
bool make_launch(const char *folder, Launch &l, char *why, size_t cap);

}  // namespace studio::game
