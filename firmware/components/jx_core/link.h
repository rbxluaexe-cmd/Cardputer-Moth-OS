// JANUS Link protocol "JXL1" (device <-> PC app). Spec: docs/dev/PHASE3_BRIEF.md.
// The protocol logic is platform-free: it runs on the device (console reader task, USB-Serial-JTAG) and in the
// PC simulator tools/sim/linksim (TCP 127.0.0.1:7878) against the same jx::storage / clock / sound code.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "link_io.h"

namespace jx::link {

constexpr int kMaxLine = 1024;       // longest accepted command line (bytes, without the '\n')
constexpr int kBufSize = 16384;      // transfer buffer (heap, allocated per get/put command, freed after)
constexpr int kPutChunk = 4096;      // PC -> device chunk; the device acks each one
constexpr uint32_t kPutTimeoutMs = 3000;  // put: no byte for this long -> "err timeout", the .part is removed

// Called for every complete input line ('\r' and '\n' already stripped, NUL-terminated, may be modified).
// `overflow`: the line was longer than kMaxLine and `line` holds only its start.
// Returns true if it was a tagged protocol line ("#<tag> ...") and has been answered; false = not ours.
bool handle_line(Io &io, char *line, bool overflow);

// ---- pieces exposed for the host tests ----
// Splits in place on spaces/tabs. "..." groups, with \" and \\ escapes. Returns argc, or -1 for an unterminated
// quote. At most `max` arguments (extra ones are dropped).
int tokenize(char *s, char **argv, int max);
// CRC-32 (IEEE / zlib.crc32): crc32(0, data, n), chain with crc32(prev, more, m).
uint32_t crc32(uint32_t crc, const void *data, size_t n);
// Path rules: absolute, root /data or /sd, no empty / "." / ".." components, no '\\' ':' '*' '?' '"' '<' '>' '|'
// or control characters. Returns 0 = /data, 1 = /sd, -1 = denied. *depth = number of components below the root.
int path_root(const char *path, int *depth);

// ---- platform hooks (link.cpp implements them on the device; the host program provides its own) ----
struct DevInfo {
    const char *app;   // "MENU" / "SCHOOL" / "STUDIO"
    const char *ver;   // firmware version (git describe)
    uint32_t heap;     // free internal heap, bytes
    uint16_t bat_mv;
    uint8_t bat_pct;
    bool usb;
};
void platform_info(DevInfo &out);
// The current frame as RGB565 (W x H). *byteswapped = true if pixels are stored big-endian (the device's panel
// order); the protocol always sends little-endian. Read it between fs_lock()/fs_unlock() (a whole frame).
const uint16_t *platform_framebuffer(int *w, int *h, bool *byteswapped);
// "#13 drive": called after "ok" has been sent. The device restarts into USB drive mode (does not return).
bool platform_has_drive();  // false in Lite: no menu app to host drive mode (yet)
void platform_drive(uint32_t test_leave_s = 0);  // test_leave_s > 0: drive mode ends by itself after that long

}  // namespace jx::link
