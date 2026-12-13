// JANUS Link transport: the few things the JXL1 protocol code (link.cpp) needs from the byte pipe it runs on.
// Two implementations: the device's USB-Serial-JTAG console (console.cpp) and the PC simulator's TCP socket
// (tools/sim/linksim). Only one protocol command runs at a time, always on the thread that reads the lines.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace jx::link {

class Io {
public:
    // Reads up to n bytes. Bytes already received after the current command line come first. Waits at most
    // timeout_ms for the first byte. Returns the count (> 0), 0 on timeout, < 0 if the peer is gone.
    virtual int read(void *buf, size_t n, uint32_t timeout_ms) = 0;
    // Writes all n bytes exactly as given (no newline translation). Only call while holding lock().
    // false = the peer stopped reading (timeout) or is gone; the rest of the frame is lost.
    virtual bool write(const void *buf, size_t n) = 0;
    // Output mutex: the same one log lines and console replies take, so nothing lands inside a binary frame.
    // Not recursive. Lock order: fs_lock() before lock(), never the other way round.
    virtual void lock() = 0;
    virtual void unlock() = 0;
    // File-system / UI lock (device: console::frame_lock). Held per chunk of file work, never across a transfer.
    virtual void fs_lock() {}
    virtual void fs_unlock() {}

protected:
    ~Io() = default;
};

}  // namespace jx::link
