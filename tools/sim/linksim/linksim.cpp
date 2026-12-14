// linksim: the JANUS Link protocol (JXL1) on the PC, over TCP, so the PC app can be built and tested without the
// device. The protocol code is the device's own firmware/components/jx_core/link.cpp, on top of the real
// jx::storage (host mapping: /data -> <root>/data, /sd -> <root>/sd) and the simulator's core stubs.
//
//   linksim [--port 7878] [--root DIR] [--nosd] [--app SCHOOL|STUDIO|MENU] [--quiet] [--once] [--verbose]
//     --root    folder holding data/ and sd/ (default: $JX_SIM_ROOT, else tools/sim/simfs_link)
//     --nosd    behave as if no microSD card is inserted
//     --quiet   no fake ESP-IDF log lines (by default a log line is sent every 150 ms and before each reply,
//               so clients prove they ignore untagged output; it never lands inside a binary frame)
//     --once    exit after the first client disconnects (for scripted tests)
// One client at a time, on 127.0.0.1 only. Untagged lines get a console-style answer ("help", "log <text>").
// "#N drive" answers ok and then drops the connection, like the device restarting into USB drive mode.
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include <atomic>
#include <chrono>
#include <locale.h>
#include <stdarg.h>
#include <mutex>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <thread>

#include "jx_core.h"
#include "link.h"
#include "sim_core.h"

using namespace jx;

static std::string g_app = "SCHOOL";
static bool g_verbose = false;
static std::mutex g_out;                   // the output lock: replies, frames and fake log lines
static SOCKET g_client = INVALID_SOCKET;   // guarded by g_out (the noise thread writes to it too)
static std::atomic<bool> g_drive{false};
static auto g_t0 = std::chrono::steady_clock::now();

static uint32_t ms_since_start()
{
    return (uint32_t)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - g_t0).count();
}

static bool send_all(SOCKET s, const void *buf, size_t n)
{
    const char *p = (const char *)buf;
    while (n) {
        int k = send(s, p, (int)(n > 65536 ? 65536 : n), 0);
        if (k <= 0) return false;
        p += k;
        n -= (size_t)k;
    }
    return true;
}

class SockIo final : public link::Io {
public:
    explicit SockIo(SOCKET s) : s_(s) {}
    // Bytes already received after the current line come first (same contract as the device's console).
    int read(void *buf, size_t n, uint32_t timeout_ms) override
    {
        if (pos_ < len_) return take(buf, n);
        int r = fill(timeout_ms);
        return r > 0 ? take(buf, n) : r;
    }
    bool write(const void *buf, size_t n) override { return send_all(s_, buf, n); }
    void lock() override { g_out.lock(); }
    void unlock() override { g_out.unlock(); }

    // Line reader: next byte, waiting forever. -1 = connection closed.
    int next_byte()
    {
        if (pos_ >= len_ && fill(0xFFFFFFFFu) <= 0) return -1;
        return rx_[pos_++];
    }

private:
    int take(void *buf, size_t n)
    {
        size_t k = (size_t)(len_ - pos_);
        if (k > n) k = n;
        memcpy(buf, rx_ + pos_, k);
        pos_ += (int)k;
        return (int)k;
    }
    // 1 = data, 0 = timeout, -1 = closed
    int fill(uint32_t timeout_ms)
    {
        fd_set rs;
        FD_ZERO(&rs);
        FD_SET(s_, &rs);
        timeval tv = {(long)(timeout_ms / 1000), (long)(timeout_ms % 1000) * 1000};
        int r = select(0, &rs, nullptr, nullptr, timeout_ms == 0xFFFFFFFFu ? nullptr : &tv);
        if (r == 0) return 0;
        if (r < 0) return -1;
        int k = recv(s_, (char *)rx_, sizeof rx_, 0);
        if (k <= 0) return -1;
        pos_ = 0;
        len_ = k;
        return 1;
    }
    SOCKET s_;
    uint8_t rx_[8192];
    int pos_ = 0, len_ = 0;
};

// A fake ESP-IDF log line, under the output lock (like the device's esp_log_set_vprintf hook).
static void log_line(const char *fmt, ...)
{
    char msg[300], line[360];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    int n = snprintf(line, sizeof line, "I (%u) linksim: %s\r\n", ms_since_start(), msg);
    std::lock_guard<std::mutex> g(g_out);
    if (g_client != INVALID_SOCKET) send_all(g_client, line, (size_t)n);
}

static void plain(SockIo &io, const char *text)
{
    std::string s = std::string(text) + "\r\n";
    io.lock();
    io.write(s.data(), s.size());
    io.unlock();
}

// Untagged lines: a tiny stand-in for the device's classic console.
static void console_line(SockIo &io, char *line)
{
    if (!line[0]) return;
    if (!strcmp(line, "help")) {
        plain(io, "  help       list commands");
        plain(io, "  log <text> print a fake log line");
        plain(io, "  (everything else: the #<tag> JXL1 protocol)");
        plain(io, "ok");
    } else if (!strncmp(line, "log ", 4)) {
        log_line("%s", line + 4);
    } else {
        std::string s = std::string("err unknown command '") + line + "' (try: help)";
        plain(io, s.c_str());
    }
}

// ---- platform hooks for link.cpp ----
namespace jx::link {
void platform_info(DevInfo &out)
{
    out.app = g_app.c_str();
    out.ver = "linksim";
    out.heap = 110 * 1024;
    out.bat_mv = 4012;
    out.bat_pct = 83;
    out.usb = true;
}

const uint16_t *platform_framebuffer(int *w, int *h, bool *byteswapped)
{
    static uint16_t fb[240 * 135];
    // A test card: horizontal red ramp, vertical green ramp, blue checker, white 1-px border.
    for (int y = 0; y < 135; y++)
        for (int x = 0; x < 240; x++) {
            uint16_t r = (uint16_t)(x * 31 / 239), g = (uint16_t)(y * 63 / 134), b = ((x / 15 + y / 15) & 1) ? 31 : 0;
            uint16_t v = (uint16_t)((r << 11) | (g << 5) | b);
            if (x == 0 || y == 0 || x == 239 || y == 134) v = 0xFFFF;
            fb[y * 240 + x] = v;
        }
    *w = 240;
    *h = 135;
    *byteswapped = false;
    return fb;
}

bool platform_has_drive() { return true; }
void platform_drive(uint32_t) { g_drive = true; }
}  // namespace jx::link

static void sync_clock()
{
    // The core stub's clock is fake and only moves when told: keep it running at real speed.
    static auto last = std::chrono::steady_clock::now();
    auto now = std::chrono::steady_clock::now();
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now - last).count();
    if (ms > 0) {
        sim_clock_advance((uint32_t)ms);
        last += std::chrono::milliseconds(ms);
    }
}

static void serve(SOCKET c, bool quiet)
{
    SockIo io(c);
    static char line[link::kMaxLine + 1];
    int n = 0;
    bool over = false;
    for (;;) {
        int b = io.next_byte();
        if (b < 0) break;
        if (b == '\r') continue;
        if (b != '\n') {
            if (n < link::kMaxLine) line[n++] = (char)b;
            else over = true;
            continue;
        }
        line[n] = 0;
        sync_clock();
        if (g_verbose) printf("<< %.120s%s\n", line, over ? " [too long]" : "");
        if (!quiet) log_line("got %d bytes", n);  // lands between replies, never inside one
        if (!link::handle_line(io, line, over)) console_line(io, line);
        n = 0;
        over = false;
        if (g_drive) {
            printf("drive mode requested: closing the connection (the device would restart into USB drive mode)\n");
            g_drive = false;
            break;
        }
    }
}

int main(int argc, char **argv)
{
    int port = 7878;
    bool nosd = false, quiet = false, once = false;
    std::string root;
    if (const char *r = getenv("JX_SIM_ROOT")) root = r;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        auto val = [&]() -> const char * { return i + 1 < argc ? argv[++i] : ""; };
        if (a == "--port") port = atoi(val());
        else if (a == "--root") root = val();
        else if (a == "--nosd") nosd = true;
        else if (a == "--app") g_app = val();
        else if (a == "--quiet") quiet = true;
        else if (a == "--once") once = true;
        else if (a == "--verbose") g_verbose = true;
        else {
            fprintf(stderr, "usage: linksim [--port 7878] [--root DIR] [--nosd] [--app SCHOOL|STUDIO|MENU] [--quiet] [--once] [--verbose]\n");
            return 2;
        }
    }
    setlocale(LC_ALL, ".UTF8");  // file names are UTF-8 (the manifest also sets the process code page)
    if (root.empty()) root = std::string(SIM_FS_DIR) + "/simfs_link";
    _putenv_s("JX_SIM_ROOT", root.c_str());
    if (nosd) _putenv_s("JX_SIM_NOSD", "1");
    storage::init();

    // Fake clock = the PC's clock.
    time_t t = time(nullptr);
    struct tm lt;
    localtime_s(&lt, &t);
    sim_clock_set_local(lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday, lt.tm_hour, lt.tm_min);
    sim_clock_advance((uint32_t)lt.tm_sec * 1000);
    sync_clock();

    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) { fprintf(stderr, "WSAStartup failed\n"); return 1; }
    SOCKET ls = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    BOOL excl = TRUE;
    setsockopt(ls, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char *)&excl, sizeof excl);
    sockaddr_in addr = {};
    addr.sin_family = AF_INET;
    addr.sin_port = htons((u_short)port);
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
    if (bind(ls, (sockaddr *)&addr, sizeof addr) != 0 || listen(ls, 1) != 0) {
        fprintf(stderr, "cannot listen on 127.0.0.1:%d (error %d)\n", port, WSAGetLastError());
        return 1;
    }
    printf("linksim: JXL1 on 127.0.0.1:%d, root %s, app %s, sd %s, log noise %s\n", port, root.c_str(), g_app.c_str(),
           nosd ? "no" : "yes", quiet ? "off" : "on");
    fflush(stdout);

    std::atomic<bool> stop{false};
    std::thread noise;
    if (!quiet)
        noise = std::thread([&] {
            unsigned k = 0;
            while (!stop) {
                std::this_thread::sleep_for(std::chrono::milliseconds(150));
                log_line("noise %u (heap 110592)", ++k);
            }
        });

    for (;;) {
        SOCKET c = accept(ls, nullptr, nullptr);
        if (c == INVALID_SOCKET) break;
        BOOL nd = TRUE;
        setsockopt(c, IPPROTO_TCP, TCP_NODELAY, (const char *)&nd, sizeof nd);
        printf("client connected\n");
        fflush(stdout);
        {
            std::lock_guard<std::mutex> g(g_out);
            g_client = c;
        }
        serve(c, quiet);
        {
            std::lock_guard<std::mutex> g(g_out);
            g_client = INVALID_SOCKET;
        }
        closesocket(c);
        printf("client disconnected\n");
        fflush(stdout);
        if (once) break;
    }
    stop = true;
    if (noise.joinable()) noise.join();
    closesocket(ls);
    WSACleanup();
    return 0;
}
