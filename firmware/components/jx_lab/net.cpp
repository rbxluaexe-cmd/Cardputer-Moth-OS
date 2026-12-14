// LAN helpers on lwIP sockets: SSDP multicast search and one-shot plain HTTP (see jx_net.h). Blocking: workers only.
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_log.h"
#include "esp_timer.h"
#include "lwip/inet.h"
#include "lwip/sockets.h"
#include "jx_net.h"

namespace jx::lab::net {
namespace {

const char *TAG = "lab.net";

int64_t now_ms() { return esp_timer_get_time() / 1000; }

void set_timeout(int s, int opt, uint32_t ms)
{
    struct timeval tv = {(time_t)(ms / 1000), (suseconds_t)((ms % 1000) * 1000)};
    setsockopt(s, SOL_SOCKET, opt, &tv, sizeof tv);
}

}  // namespace

int ssdp_search(const char *st, uint32_t ms, Found *out, int max)
{
    int s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s < 0) return -1;
    set_timeout(s, SO_RCVTIMEO, 250);
    struct sockaddr_in to = {};
    to.sin_family = AF_INET;
    to.sin_port = htons(1900);
    to.sin_addr.s_addr = inet_addr("239.255.255.250");
    char req[160];
    const int n = snprintf(req, sizeof req,
                           "M-SEARCH * HTTP/1.1\r\nHost: 239.255.255.250:1900\r\nMan: \"ssdp:discover\"\r\n"
                           "ST: %s\r\nMX: 2\r\n\r\n", st);
    int found = 0;
    const int64_t end = now_ms() + ms;
    int64_t next_send = 0;
    char buf[512];
    while (now_ms() < end) {
        if (now_ms() >= next_send) {  // 3 tries: multicast over Wi-Fi drops packets
            sendto(s, req, (size_t)n, 0, (struct sockaddr *)&to, sizeof to);
            next_send = now_ms() + (int64_t)ms / 3;
        }
        const int r = recv(s, buf, sizeof buf - 1, 0);
        if (r <= 0) continue;
        buf[r] = 0;
        Found f = {};
        if (!parse_location(buf, f.ip, sizeof f.ip, &f.port)) continue;
        bool dup = false;
        for (int i = 0; i < found && i < max; i++) dup |= !strcmp(out[i].ip, f.ip) && out[i].port == f.port;
        if (!dup && found < max) out[found++] = f;
    }
    close(s);
    return found;
}

int http_request(const char *method, const char *ip, uint16_t port, const char *path, char *body, size_t cap,
                 uint32_t timeout_ms)
{
    if (body && cap) body[0] = 0;
    struct sockaddr_in a = {};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    if (!inet_aton(ip, &a.sin_addr)) return -1;
    int s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s < 0) return -1;
    // connect with a timeout: non-blocking connect, then wait for writable
    fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK);
    int r = connect(s, (struct sockaddr *)&a, sizeof a);
    if (r < 0 && errno != EINPROGRESS) { close(s); return -1; }
    if (r < 0) {
        fd_set w;
        FD_ZERO(&w);
        FD_SET(s, &w);
        struct timeval tv = {(time_t)(timeout_ms / 1000), (suseconds_t)((timeout_ms % 1000) * 1000)};
        int err = 0;
        socklen_t el = sizeof err;
        if (select(s + 1, nullptr, &w, nullptr, &tv) <= 0 || getsockopt(s, SOL_SOCKET, SO_ERROR, &err, &el) || err) {
            close(s);
            return -1;
        }
    }
    fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) & ~O_NONBLOCK);
    set_timeout(s, SO_RCVTIMEO, timeout_ms);
    set_timeout(s, SO_SNDTIMEO, timeout_ms);
    char req[256];
    const int n = snprintf(req, sizeof req, "%s %s HTTP/1.1\r\nHost: %s:%u\r\nContent-Length: 0\r\nConnection: close\r\n\r\n",
                           method, path, ip, (unsigned)port);
    if (n <= 0 || n >= (int)sizeof req || send(s, req, (size_t)n, 0) != n) { close(s); return -1; }
    // read the status line + headers into a small buffer, then the body into the caller's
    char head[512];
    size_t hl = 0;
    int status = -1;
    const char *body_start = nullptr;
    while (hl < sizeof head - 1) {
        r = recv(s, head + hl, sizeof head - 1 - hl, 0);
        if (r <= 0) break;
        hl += (size_t)r;
        head[hl] = 0;
        if ((body_start = strstr(head, "\r\n\r\n"))) { body_start += 4; break; }
    }
    head[hl] = 0;
    if (!strncmp(head, "HTTP/1.", 7) && strlen(head) > 12) status = atoi(head + 9);
    if (body && cap && body_start) {
        size_t bl = hl - (size_t)(body_start - head);
        if (bl > cap - 1) bl = cap - 1;
        memcpy(body, body_start, bl);
        while (bl < cap - 1) {
            r = recv(s, body + bl, cap - 1 - bl, 0);
            if (r <= 0) break;
            bl += (size_t)r;
        }
        body[bl] = 0;
    }
    close(s);
    if (status < 0) ESP_LOGW(TAG, "%s %s:%u%s: no answer", method, ip, (unsigned)port, path);
    return status;
}

}  // namespace jx::lab::net
