// Host tests of the IR encoders, the code database and the .ir file reader (no device needed).
//   tools/ir/ir_test.ps1   (or: cmake -S tools/sim -B build_ir && cmake --build build_ir --target ir_test)
// Reference frames are worked out by hand from the published protocol descriptions (comments give the bits),
// and the Panasonic one is the well-known 48-bit power code 0x400401 00BCBD. A passing test means the encoder
// matches those descriptions; only a real TV can say a code works.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>
#include "jx_irdb.h"
#include "jx_irfile.h"
#include "jx_net.h"

using namespace jx::lab;

static int g_fail = 0, g_ok = 0;
#define CHECK(c, ...) do { if (c) g_ok++; else { g_fail++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static std::vector<uint16_t> enc(IrProto p, uint32_t a, uint32_t c, bool tog = false, IrFrameInfo *fi = nullptr)
{
    uint16_t b[400];
    IrFrameInfo f;
    size_t n = ir_encode(p, a, c, tog, b, 400, &f);
    if (fi) *fi = f;
    return std::vector<uint16_t>(b, b + n);
}

// Pulse-distance decode: after a 2-entry leader, bit i = long space. Returns the bits LSB first.
static std::vector<uint8_t> pd_bytes(const std::vector<uint16_t> &t, int nbits, uint16_t split)
{
    std::vector<uint8_t> out((nbits + 7) / 8, 0);
    for (int i = 0; i < nbits; i++)
        if (t[2 + 2 * i + 1] > split) out[i / 8] |= (uint8_t)(1 << (i % 8));
    return out;
}

// Manchester: expand a train into half-bit levels of unit T, starting with the first mark.
static std::string halves(const std::vector<uint16_t> &t, size_t from, int T)
{
    std::string s;
    for (size_t i = from; i < t.size(); i++) {
        int k = (t[i] + T / 2) / T;
        s.append((size_t)k, (i % 2 == 0) ? '1' : '0');
    }
    while (!s.empty() && s.back() == '0') s.pop_back();  // a trailing space is just the LED staying off
    return s;
}

static void test_encoders()
{
    IrFrameInfo fi;
    // NEC addr 0x04 cmd 0x08 (an LG power-ish code): bytes 04 FB 08 F7, 9000/4500 leader, stop mark
    auto t = enc(IrProto::NEC, 0x04, 0x08, false, &fi);
    CHECK(t.size() == 2 + 64 + 1, "NEC size %zu", t.size());
    CHECK(t[0] == 9000 && t[1] == 4500 && t.back() == 560, "NEC leader/stop");
    auto b = pd_bytes(t, 32, 1000);
    CHECK(b[0] == 0x04 && b[1] == 0xFB && b[2] == 0x08 && b[3] == 0xF7, "NEC bytes %02X %02X %02X %02X", b[0], b[1], b[2], b[3]);
    CHECK(fi.carrier_hz == 38000 && fi.nec_repeat && fi.period_us == 110000, "NEC info");
    // NECext: address 16 bits as is, command 16 bits as is (Flipper meaning)
    t = enc(IrProto::NECext, 0x7F00, 0xEA15);
    b = pd_bytes(t, 32, 1000);
    CHECK(b[0] == 0x00 && b[1] == 0x7F && b[2] == 0x15 && b[3] == 0xEA, "NECext bytes");
    // NEC42: 13 + 13 + 8 + 8 bits
    t = enc(IrProto::NEC42, 0x1C, 0x12);
    CHECK(t.size() == 2 + 84 + 1, "NEC42 size %zu", t.size());
    b = pd_bytes(t, 42, 1000);
    uint64_t v = 0;
    for (int i = 5; i >= 0; i--) v = (v << 8) | b[i];
    CHECK((v & 0x1FFF) == 0x1C && ((v >> 13) & 0x1FFF) == (~0x1Cu & 0x1FFF) && ((v >> 26) & 0xFF) == 0x12 &&
              ((v >> 34) & 0xFF) == 0xED, "NEC42 fields");
    // Samsung32 addr 7 cmd 2 (Samsung TV power): 07 07 02 FD, 4500/4500 leader
    t = enc(IrProto::Samsung, 0x07, 0x02, false, &fi);
    b = pd_bytes(t, 32, 1000);
    CHECK(t[0] == 4500 && t[1] == 4500 && b[0] == 7 && b[1] == 7 && b[2] == 2 && b[3] == 0xFD, "Samsung32");
    // Sony SIRC 12: addr 1 cmd 21 (Sony TV power). cmd 0010101 + addr 00001, LSB first -> marks after a 2400 lead
    t = enc(IrProto::Sony12, 1, 21, false, &fi);
    const uint16_t sony[] = {2400, 600, 1200, 600, 600, 600, 1200, 600, 600, 600, 1200, 600, 600, 600, 600,
                             600, 1200, 600, 600, 600, 600, 600, 600, 600, 600};
    CHECK(t.size() == 25 && !memcmp(t.data(), sony, sizeof sony), "SIRC12 frame");
    CHECK(fi.carrier_hz == 40000 && fi.min_frames == 3 && fi.period_us == 45000, "SIRC info");
    CHECK(enc(IrProto::Sony15, 0x97, 0x2A).size() == 31 && enc(IrProto::Sony20, 0x1A0B, 0x15).size() == 41, "SIRC15/20 sizes");
    // RC5 addr 0 cmd 12 (Philips standby), toggle 0: bits 1 1 0 00000 001100, '1' = space+mark, '0' = mark+space
    t = enc(IrProto::RC5, 0, 12, false, &fi);
    std::string h = halves(t, 0, 889);
    const char *bits = "11000000001100";
    std::string want;
    for (const char *p = bits; *p; p++) want += *p == '1' ? "01" : "10";
    want = want.substr(1);  // the first half (a space) is not sent
    while (!want.empty() && want.back() == '0') want.pop_back();
    CHECK(h == want, "RC5 halves %s vs %s", h.c_str(), want.c_str());
    CHECK(fi.carrier_hz == 36000, "RC5 carrier");
    // RC5X cmd 0x05 -> command 69: field bit 0
    h = halves(enc(IrProto::RC5X, 0x05, 0x05), 0, 889);
    want.clear();
    for (const char *p = "10000101000101"; *p; p++) want += *p == '1' ? "01" : "10";
    want = want.substr(1);
    while (!want.empty() && want.back() == '0') want.pop_back();
    CHECK(h == want, "RC5X halves %s vs %s", h.c_str(), want.c_str());
    // RC6 mode 0 addr 0 cmd 0x0C (Philips standby): leader 2666/889, 1 000 T(=0, double) 00000000 00001100
    t = enc(IrProto::RC6, 0x00, 0x0C);
    CHECK(t[0] == 2666, "RC6 leader");
    h = halves(t, 2, 444);  // from the start bit, unit 444; leader space 889 = 2 units comes first
    std::string w = "";
    auto bit = [&](bool one, int len) { w += std::string(len, one ? '1' : '0') + std::string(len, one ? '0' : '1'); };
    bit(true, 1);
    for (int i = 0; i < 3; i++) bit(false, 1);
    bit(false, 2);
    for (int i = 7; i >= 0; i--) bit((0x00 >> i) & 1, 1);
    for (int i = 7; i >= 0; i--) bit((0x0C >> i) & 1, 1);
    while (!w.empty() && w.back() == '0') w.pop_back();
    CHECK(h == w, "RC6 halves\n  got  %s\n  want %s", h.c_str(), w.c_str());
    CHECK(t[1] == 889 + 0, "RC6 leader space (start bit begins with a mark) %u", t[1]);
    // Kaseikyo: Panasonic TV power from Flipper-IRDB (address 80 02 20 00, command D0 03 00 00)
    // must give the bytes 02 20 80 00 3D BD (the classic Panasonic 0x400401 00BCBD, MSB-first notation)
    t = enc(IrProto::Kaseikyo, 0x00200280, 0x03D0, false, &fi);
    b = pd_bytes(t, 48, 864);
    const uint8_t pana[] = {0x02, 0x20, 0x80, 0x00, 0x3D, 0xBD};
    CHECK(!memcmp(b.data(), pana, 6), "Kaseikyo bytes %02X %02X %02X %02X %02X %02X", b[0], b[1], b[2], b[3], b[4], b[5]);
    CHECK(t[0] == 3456 && t[1] == 1728 && t.size() == 2 + 96 + 1, "Kaseikyo frame");
    // RCA addr 0xF cmd 0x54: 4 + 8 bits then both inverted, 4000/4000 leader
    t = enc(IrProto::RCA, 0xF, 0x54);
    b = pd_bytes(t, 24, 1500);
    uint32_t r = b[0] | (b[1] << 8) | (b[2] << 16);
    CHECK((r & 0xF) == 0xF && ((r >> 4) & 0xFF) == 0x54 && ((r >> 12) & 0xF) == 0 && ((r >> 16) & 0xFF) == 0xAB, "RCA %06X", r);
    // Pioneer: NEC data at 40 kHz with 8500/4225 lead, 2 frames
    t = enc(IrProto::Pioneer, 0xAA, 0x1C, false, &fi);
    b = pd_bytes(t, 32, 1000);
    CHECK(t[0] == 8500 && t[1] == 4225 && b[0] == 0xAA && b[1] == 0x55 && b[2] == 0x1C && b[3] == 0xE3, "Pioneer");
    CHECK(fi.carrier_hz == 40000 && fi.min_frames == 2, "Pioneer info");
    // too small a buffer: 0, never a cut frame
    uint16_t small[10];
    CHECK(ir_encode(IrProto::NEC, 1, 2, false, small, 10, nullptr) == 0, "overflow -> 0");
    CHECK(ir_encode(IrProto::Count, 1, 2, false, small, 10, nullptr) == 0, "unknown -> 0");
    CHECK(ir_proto_from_name("Samsung32") == IrProto::Samsung && ir_proto_from_name("SIRC20") == IrProto::Sony20 &&
              ir_proto_from_name("Foo") == IrProto::Count, "names");
}

static void test_db()
{
    using namespace irdb;
    CHECK(cat_count() >= 4, "categories %d", cat_count());
    CHECK(!strcmp(cat_name(0), "TV"), "first category TV");
    CHECK(!strcmp(key_name(Power), "Power") && !strcmp(key_name(PowerOff), "Power off") && !strcmp(key_name(D7), "7"),
          "standard key names line up with the generator");
    // every parsed signal encodes; every raw signal has timings
    uint16_t buf[400];
    int bad = 0, raws = 0;
    for (int i = 0; i < kDb.n_sigs; i++) {
        IrSignal s = signal(i);
        if (s.proto == IrProto::Raw) {
            raws++;
            if (s.n < 2 || !s.raw || s.b < 10000) bad++;
        } else if (!ir_encode(s.proto, s.a, s.b, false, buf, 400, nullptr)) bad++;
    }
    CHECK(bad == 0, "%d signals do not encode", bad);
    // brands sorted, every remote has buttons, Samsung TV power is the well-known 07/02
    int tv = 0, sam = find_brand(tv, "samsung");
    CHECK(sam >= 0 && set_count(sam) > 0, "Samsung TVs");
    bool found = false;
    for (int i = 0; i < set_count(sam) && !found; i++) {
        int sg = set_find(set_index(sam, i), Power);
        if (sg >= 0) {
            IrSignal s = signal(sg);
            found = s.proto == IrProto::Samsung && s.a == 7 && s.b == 2;
        }
    }
    CHECK(found, "Samsung power 07/02 in the database");
    const uint16_t *u;
    int nu = universal(tv, Power, &u);
    CHECK(nu > 50, "universal TV power codes: %d", nu);
    int sets[8];
    int ns = sets_with(tv, Power, u[0], sets, 8);
    CHECK(ns >= 1 && set_find(sets[0], Power) == u[0], "the top universal code maps back to remotes (%d)", ns);
    int total_brands = 0;
    for (int c = 0; c < cat_count(); c++) total_brands += brand_count(c);
    printf("database: %d categories, %d brands, %d remotes, %d signals (%d raw), %d TV power codes\n", cat_count(),
           total_brands, kDb.n_sets, kDb.n_sigs, raws, nu);
}

static void test_file(const char *dir)
{
    std::string p = std::string(dir) + "/ir_test_remote.ir";
    FILE *f = fopen(p.c_str(), "wb");
    fputs("\xEF\xBB\xBF" "Filetype: IR signals file\r\nVersion: 1\r\n#\r\nname: Power\r\ntype: parsed\r\nprotocol: Samsung32\r\n"
          "address: 07 00 00 00\r\ncommand: 02 00 00 00\r\n# \nname: Vol_up\ntype: raw\nfrequency: 38000\n"
          "duty_cycle: 0.330000\ndata: 9024 4512 579 552 579 1683 579\n#\nname: Cool_hi\ntype: parsed\n"
          "protocol: NECext\naddress: 00 7F 00 00\ncommand: 15 EA 00 00\n#\nname: Weird\ntype: parsed\n"
          "protocol: Unknown9\naddress: 00 00 00 00\ncommand: 00 00 00 00\n", f);
    fclose(f);
    irfile::Remote r;
    char err[64];
    CHECK(irfile::load(p.c_str(), &r, err, sizeof err), "load: %s", err);
    CHECK(r.n == 3 && r.skipped == 1, "buttons %d skipped %d", r.n, r.skipped);
    CHECK(r.find(irdb::Power) == 0 && r.btn[0].sig.proto == IrProto::Samsung && r.btn[0].sig.a == 7 && r.btn[0].sig.b == 2,
          "parsed button");
    int v = r.find(irdb::VolUp);
    CHECK(v == 1 && r.btn[v].sig.proto == IrProto::Raw && r.btn[v].sig.n == 7 && r.btn[v].sig.raw[0] == 9024 &&
              r.btn[v].sig.raw[6] == 579 && r.btn[v].sig.b == 38000, "raw button");
    CHECK(!strcmp(r.btn[2].name, "Cool hi") && r.btn[2].key == 0xFFFF && r.btn[2].sig.b == 0xEA15, "custom name");
    f = fopen(p.c_str(), "wb");
    fputs("hello\nworld\n", f);
    fclose(f);
    CHECK(!irfile::load(p.c_str(), &r, err, sizeof err) && !strcmp(err, "Not a Flipper IR file"), "not IR: %s", err);
    CHECK(!irfile::load((std::string(dir) + "/missing.ir").c_str(), &r, err, sizeof err), "missing file");
    remove(p.c_str());
}

static void test_net()
{
    using namespace jx::lab;
    char ip[16], out[64];
    uint16_t port = 0;
    const char *ans = "HTTP/1.1 200 OK\r\nCache-Control: max-age=3600\r\nST: roku:ecp\r\nlocation: http://192.168.1.134:8060/\r\n"
                      "USN: uuid:roku:ecp:X00000000000\r\n\r\n";
    CHECK(net::parse_location(ans, ip, sizeof ip, &port) && !strcmp(ip, "192.168.1.134") && port == 8060, "LOCATION");
    CHECK(!net::parse_location("HTTP/1.1 200 OK\r\nST: x\r\n\r\n", ip, sizeof ip, &port), "no LOCATION");
    CHECK(!net::parse_location("LOCATION: http://roku.local:8060/\r\n", ip, sizeof ip, &port), "LOCATION must be an IP");
    CHECK(net::xml_text("<a><user-device-name>Tom &amp; Jo&apos;s TV</user-device-name></a>", "user-device-name", out, sizeof out) &&
              !strcmp(out, "Tom & Jo's TV"), "xml entities: %s", out);
    CHECK(!net::xml_text("<a></a>", "user-device-name", out, sizeof out), "xml missing tag");
    net::url_encode("a b/é", out, sizeof out);
    CHECK(!strcmp(out, "a%20b%2F%C3%A9"), "url_encode %s", out);
    CHECK(net::is_ipv4("192.168.1.20") && !net::is_ipv4("192.168.1") && !net::is_ipv4("256.1.1.1") &&
              !net::is_ipv4("1.2.3.4.5") && !net::is_ipv4("a.b.c.d") && !net::is_ipv4("1.2.3."), "is_ipv4");
    CHECK(!strcmp(roku::ecp_key(irdb::Ok), "Select") && !strcmp(roku::ecp_key(irdb::VolUp), "VolumeUp") &&
              roku::ecp_key(irdb::Red) == nullptr, "ECP keys");
    const char *t = "hé!";
    int l = roku::lit_path(t, out, sizeof out);
    CHECK(l == 1 && !strcmp(out, "/keypress/Lit_h"), "lit h");
    l = roku::lit_path(t + 1, out, sizeof out);
    CHECK(l == 2 && !strcmp(out, "/keypress/Lit_%C3%A9"), "lit é: %s", out);
    l = roku::lit_path(t + 3, out, sizeof out);
    CHECK(l == 1 && !strcmp(out, "/keypress/Lit_%21"), "lit !");
    CHECK(roku::lit_path("", out, sizeof out) == 0, "lit end");
}

int main(int argc, char **argv)
{
    test_encoders();
    test_db();
    test_file(argc > 1 ? argv[1] : ".");
    test_net();
    printf("ir_test: %d passed, %d failed\n", g_ok, g_fail);
    return g_fail ? 1 : 0;
}
