// Small LAN helpers for the Remote app's Wi-Fi remotes (Roku): SSDP discovery and one-shot plain HTTP requests.
// The caller starts Wi-Fi and connects first (jx::wifi). Everything blocks: run it on a worker task, never on the UI.
// No TLS here on purpose: plain HTTP only (Roku's control protocol needs nothing else).
#pragma once
#include <stdint.h>
#include <stddef.h>

namespace jx::lab::net {

struct Found { char ip[16]; uint16_t port; };

// Multicast M-SEARCH for a search target ("roku:ecp"); collects distinct LOCATION answers for ms milliseconds.
// Returns how many were found (<= max), or -1 when the socket could not be made.
int ssdp_search(const char *st, uint32_t ms, Found *out, int max);

// One HTTP/1.1 request with "Connection: close" and an empty body. Returns the status code (200 ...), or -1 when
// it could not connect / timed out. When body is given, the response body (after the headers) is copied into it
// (cut to cap - 1, always 0-terminated).
int http_request(const char *method, const char *ip, uint16_t port, const char *path, char *body, size_t cap,
                 uint32_t timeout_ms);

// ---- platform-free helpers (host-tested) ----
// "LOCATION: http://192.168.1.20:8060/" in an SSDP answer -> ip + port. false if there is none.
bool parse_location(const char *resp, char *ip, size_t ipcap, uint16_t *port);
// Text of the first <tag>...</tag> in an XML document (entities &amp; &lt; &gt; &quot; &apos; decoded). false if none.
bool xml_text(const char *xml, const char *tag, char *out, size_t cap);
// Percent-encodes every byte that is not A-Z a-z 0-9 - _ . ~ ; returns the length (cut to fit, always 0-terminated).
size_t url_encode(const char *in, char *out, size_t cap);
// A dotted IPv4 address ("192.168.1.20")?
bool is_ipv4(const char *s);

}  // namespace jx::lab::net

namespace jx::lab::roku {
// Roku External Control Protocol key name for a standard remote key (jx::lab::irdb::Key), nullptr if Roku has none.
const char *ecp_key(int irdb_key);
// "/keypress/Lit_%C3%A9" for one UTF-8 character starting at s; returns its byte length (0 at the end of s).
int lit_path(const char *s, char *out, size_t cap);
}  // namespace jx::lab::roku
