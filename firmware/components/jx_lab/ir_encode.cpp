// IR protocol encoders: one frame of timings per code. Platform-free (device, PC simulator, host tests).
// Address / command meaning follows the Flipper Zero ".ir" format, so Flipper-IRDB codes send as recorded.
// Timings are the published protocol timings (NEC, Samsung, Sony SIRC, Philips RC5/RC6, Panasonic Kaseikyo, RCA,
// Pioneer). Bits go out least significant first unless the comment says otherwise.
#include <string.h>
#include "jx_lab.h"

namespace jx::lab {
namespace {

// Builds a mark/space train into a caller buffer; same-level entries merge, a train never starts with a space.
struct Out {
    uint16_t *us;
    size_t cap, n = 0;
    bool mark_next = true, overflow = false;
    void add(bool mark, uint32_t d)
    {
        if (!d) return;
        if (n && mark != mark_next) {
            uint32_t v = us[n - 1] + d;
            us[n - 1] = (uint16_t)(v > 65535 ? 65535 : v);
            return;
        }
        if (n == 0 && !mark) return;
        if (n >= cap) { overflow = true; return; }
        us[n++] = (uint16_t)(d > 65535 ? 65535 : d);
        mark_next = !mark;
    }
    void m(uint32_t d) { add(true, d); }
    void s(uint32_t d) { add(false, d); }
    // pulse-distance bits: every bit is a mark, then a short (0) or long (1) space
    void pd(const uint8_t *bytes, int nbits, uint32_t mk, uint32_t s0, uint32_t s1)
    {
        for (int i = 0; i < nbits; i++) {
            m(mk);
            s((bytes[i / 8] >> (i % 8)) & 1 ? s1 : s0);
        }
    }
    void pd32(uint32_t v, int nbits, uint32_t mk, uint32_t s0, uint32_t s1)
    {
        uint8_t b[4] = {(uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24)};
        pd(b, nbits, mk, s0, s1);
    }
};

}  // namespace

const char *ir_proto_name(IrProto p)
{
    switch (p) {
        case IrProto::NEC: return "NEC";
        case IrProto::Samsung: return "Samsung";
        case IrProto::Sony12: return "Sony 12";
        case IrProto::Sony15: return "Sony 15";
        case IrProto::Sony20: return "Sony 20";
        case IrProto::RC5: return "RC5";
        case IrProto::NECext: return "NEC ext";
        case IrProto::NEC42: return "NEC42";
        case IrProto::NEC42ext: return "NEC42 ext";
        case IrProto::RC5X: return "RC5X";
        case IrProto::RC6: return "RC6";
        case IrProto::Kaseikyo: return "Kaseikyo";
        case IrProto::RCA: return "RCA";
        case IrProto::Pioneer: return "Pioneer";
        case IrProto::Raw: return "Raw";
        default: break;
    }
    return "?";
}

IrProto ir_proto_from_name(const char *n)
{
    static const struct { const char *n; IrProto p; } k[] = {
        {"NEC", IrProto::NEC},         {"Samsung32", IrProto::Samsung}, {"SIRC", IrProto::Sony12},
        {"SIRC15", IrProto::Sony15},   {"SIRC20", IrProto::Sony20},     {"RC5", IrProto::RC5},
        {"NECext", IrProto::NECext},   {"NEC42", IrProto::NEC42},       {"NEC42ext", IrProto::NEC42ext},
        {"RC5X", IrProto::RC5X},       {"RC6", IrProto::RC6},           {"Kaseikyo", IrProto::Kaseikyo},
        {"RCA", IrProto::RCA},         {"Pioneer", IrProto::Pioneer},
    };
    for (const auto &x : k)
        if (!strcmp(n, x.n)) return x.p;
    return IrProto::Count;
}

size_t ir_encode(IrProto p, uint32_t addr, uint32_t cmd, bool toggle, uint16_t *buf, size_t cap, IrFrameInfo *info)
{
    IrFrameInfo fi = {38000, 0, 0, 1, false};
    Out o{buf, cap};
    switch (p) {
        case IrProto::NEC:
        case IrProto::NECext:
        case IrProto::NEC42:
        case IrProto::NEC42ext:
        case IrProto::Pioneer: {
            uint8_t d[6] = {};
            int nbits = 32;
            if (p == IrProto::NEC || p == IrProto::Pioneer) {
                // Lab custom codes used addr > 0xFF as a 16 bit (extended) address; Flipper NEC is 8 bit
                uint32_t a = (p == IrProto::NEC && addr > 0xFF) ? (addr & 0xFFFF) : ((addr & 0xFF) | ((~addr & 0xFF) << 8));
                d[0] = (uint8_t)a; d[1] = (uint8_t)(a >> 8);
                d[2] = (uint8_t)cmd; d[3] = (uint8_t)~cmd;
            } else if (p == IrProto::NECext) {
                d[0] = (uint8_t)addr; d[1] = (uint8_t)(addr >> 8);
                d[2] = (uint8_t)cmd; d[3] = (uint8_t)(cmd >> 8);  // the file's command already holds both bytes
            } else {
                // 42 bits: NEC42 = address 13, ~address 13, command 8, ~command 8; NEC42ext = address 26, command 16
                uint64_t v;
                if (p == IrProto::NEC42)
                    v = (uint64_t)(addr & 0x1FFF) | ((uint64_t)(~addr & 0x1FFF) << 13) | ((uint64_t)(cmd & 0xFF) << 26) |
                        ((uint64_t)(~cmd & 0xFF) << 34);
                else
                    v = (uint64_t)(addr & 0x3FFFFFF) | ((uint64_t)(cmd & 0xFFFF) << 26);
                for (int i = 0; i < 6; i++) d[i] = (uint8_t)(v >> (8 * i));
                nbits = 42;
            }
            if (p == IrProto::Pioneer) {  // NEC data with its own timings at 40 kHz, always 2 frames
                fi.carrier_hz = 40000;
                fi.gap_us = 26000;
                fi.min_frames = 2;
                o.m(8500); o.s(4225);
                o.pd(d, 32, 500, 500, 1500);
                o.m(500);
            } else {
                fi.period_us = 110000;
                fi.nec_repeat = true;
                o.m(9000); o.s(4500);
                o.pd(d, nbits, 560, 560, 1690);
                o.m(560);
            }
            break;
        }
        case IrProto::Samsung: {
            fi.period_us = 108000;
            o.m(4500); o.s(4500);
            o.pd32((addr & 0xFF) | ((addr & 0xFF) << 8) | ((cmd & 0xFF) << 16) | ((~cmd & 0xFF) << 24), 32, 550, 550, 1650);
            o.m(550);
            break;
        }
        case IrProto::Sony12:
        case IrProto::Sony15:
        case IrProto::Sony20: {
            fi.carrier_hz = 40000;
            fi.period_us = 45000;
            fi.min_frames = 3;  // receivers want 3 identical frames
            const int abits = p == IrProto::Sony12 ? 5 : p == IrProto::Sony15 ? 8 : 13;
            const uint32_t v = (cmd & 0x7F) | ((addr & ((1u << abits) - 1)) << 7);
            o.m(2400);
            for (int i = 0; i < 7 + abits; i++) {  // pulse width: a 600 space, then a 1200 (1) or 600 (0) mark
                o.s(600);
                o.m((v >> i) & 1 ? 1200 : 600);
            }
            break;
        }
        case IrProto::RC5:
        case IrProto::RC5X: {
            fi.carrier_hz = 36000;
            fi.period_us = 114000;
            // 14 bits MSB first: start 1, field (= NOT command bit 6), toggle, 5 address bits, 6 command bits.
            // RC5X codes are the commands 64..127 (field bit 0).
            const uint32_t c = p == IrProto::RC5X ? ((cmd & 0x3F) | 0x40) : (cmd & 0x7F);
            const uint32_t v = (1u << 13) | ((c & 0x40) ? 0 : (1u << 12)) | ((toggle ? 1u : 0u) << 11) |
                               ((addr & 0x1F) << 6) | (c & 0x3F);
            for (int i = 13; i >= 0; i--) {
                if ((v >> i) & 1) { o.s(889); o.m(889); }  // RC5 '1' = space then mark (Manchester)
                else { o.m(889); o.s(889); }
            }
            break;
        }
        case IrProto::RC6: {
            // Mode 0: leader 2666 mark / 889 space, start bit 1, mode 000, toggle (double length), 8 address and
            // 8 command bits MSB first. RC6 '1' = mark then space (the opposite of RC5). Unit 444 us.
            fi.carrier_hz = 36000;
            fi.period_us = 107000;
            const int T = 444;
            o.m(2666); o.s(889);
            auto bit = [&](bool one, int len) {
                if (one) { o.m(T * len); o.s(T * len); }
                else { o.s(T * len); o.m(T * len); }
            };
            bit(true, 1);
            for (int i = 0; i < 3; i++) bit(false, 1);
            bit(toggle, 2);
            for (int i = 7; i >= 0; i--) bit((addr >> i) & 1, 1);
            for (int i = 7; i >= 0; i--) bit((cmd >> i) & 1, 1);
            break;
        }
        case IrProto::Kaseikyo: {
            // Panasonic / Kaseikyo 48 bits. Flipper's address packs id (bits 24-25), vendor (8-23), genre1 (4-7),
            // genre2 (0-3); command is 10 bits. Byte 2 carries the vendor parity, byte 5 an XOR check.
            fi.carrier_hz = 37000;
            fi.period_us = 130000;
            const uint8_t id = (addr >> 24) & 3;
            const uint16_t vendor = (addr >> 8) & 0xFFFF;
            const uint8_t g1 = (addr >> 4) & 0xF, g2 = addr & 0xF;
            uint8_t d[6];
            d[0] = (uint8_t)vendor;
            d[1] = (uint8_t)(vendor >> 8);
            uint8_t vp = d[0] ^ d[1];
            vp = (vp & 0xF) ^ (vp >> 4);
            d[2] = (uint8_t)((vp & 0xF) | (g1 << 4));
            d[3] = (uint8_t)((g2 & 0xF) | ((cmd & 0xF) << 4));
            d[4] = (uint8_t)((id << 6) | ((cmd >> 4) & 0x3F));
            d[5] = d[2] ^ d[3] ^ d[4];
            o.m(3456); o.s(1728);
            o.pd(d, 48, 432, 432, 1296);
            o.m(432);
            break;
        }
        case IrProto::RCA: {
            // 4 bit address, 8 bit command, then both inverted (24 bits). Sent at 38 kHz like the Flipper does.
            fi.gap_us = 8000;
            const uint32_t v = (addr & 0xF) | ((cmd & 0xFF) << 4) | ((~addr & 0xF) << 12) | ((~cmd & 0xFF) << 16);
            o.m(4000); o.s(4000);
            o.pd32(v, 24, 500, 1000, 2000);
            o.m(500);
            break;
        }
        default: return 0;
    }
    if (o.overflow) return 0;
    if (info) *info = fi;
    return o.n;
}

}  // namespace jx::lab
