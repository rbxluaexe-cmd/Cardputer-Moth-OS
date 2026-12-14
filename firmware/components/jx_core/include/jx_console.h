// Line-based command console on the native USB serial port (COM7).
// Used by the lead's test tools (tools/jx.py) and by the PC app.
// Binary payloads are sent base64 between "@@<TAG> ..." and "@@END" lines so they survive
// interleaved log output.
#pragma once
#include <stdint.h>
#include <stddef.h>

namespace jx::console {

using Handler = void (*)(int argc, char **argv);

void start();  // installs the USB-serial driver and the reader task; registers built-in commands
void add(const char *name, const char *help, Handler fn);
void reply(const char *fmt, ...) __attribute__((format(printf, 1, 2)));  // "ok ..." / "err ..." lines
// Send a binary blob: "@@<tag> <meta>\n" + base64 lines + "@@END\n". Thread-safe.
void send_blob(const char *tag, const char *meta, const void *data, size_t len);
// Streamed variant (for large data): begin, chunks (any size), end.
void blob_begin(const char *tag, const char *meta);
void blob_chunk(const void *data, size_t len);
void blob_end();
// Framebuffer lock: the UI loop holds it while drawing + pushing a frame; 'shot' holds it while
// reading, so screenshots never catch a half-drawn frame. [any]
void frame_lock();
void frame_unlock();
bool frame_try_lock(int ms);   // frame_lock, giving up after ms (false: not taken)
// Log tap: also hands every ESP-IDF log line (formatted, at most 95 chars, ANSI colours left in) to fn, from the
// task that logged it. The boot screen's log mode uses it while the system starts; nullptr removes it. [any]
void set_log_tap(void (*fn)(const char *line));

}  // namespace jx::console
