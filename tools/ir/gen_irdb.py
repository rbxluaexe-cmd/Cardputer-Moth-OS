#!/usr/bin/env python3
"""Build the IR code database baked into the firmware (firmware/components/jx_lab/ir_db_data.cpp).

Source: Flipper-IRDB, https://github.com/Lucaslhm/Flipper-IRDB (CC0 1.0, public domain dedication).
Only CC0 data goes into the firmware, so Moth OS (AGPL-3.0) can ship it with no licence conflict.

    git clone --depth 1 https://github.com/Lucaslhm/Flipper-IRDB ref/Flipper-IRDB
    python tools/ir/gen_irdb.py ref/Flipper-IRDB

The script reads the Flipper ".ir" text files of a few device folders, maps button names to one list of standard
names, removes duplicate remotes, and writes compact C tables (flash only, no RAM). It also builds the
"universal" lists: every distinct Power / Volume / Mute / Channel code of a category, most used first.
"""
import os
import re
import sys
from collections import Counter, OrderedDict

# Folder in Flipper-IRDB -> category shown on the device. Order = order in the app.
CATEGORIES = [
    ("TVs", "TV"),
    ("Projectors", "Projector"),
    ("SoundBars", "Soundbar"),
    ("Streaming_Devices", "Streaming box"),
    ("Audio_and_Video_Receivers", "AV receiver"),
    # Fans and ACs are left out on purpose: almost all raw recordings (~1 MB more flash), and an AC remote sends its
    # whole state (mode + temperature) in every code, so single recorded buttons are a poor remote. Load their
    # .ir files from the microSD card instead (Remote -> From microSD).
]

# Protocols the firmware encodes (must match jx::lab::IrProto order, after the 6 old ones).
PROTOS = ["NEC", "Samsung32", "SIRC", "SIRC15", "SIRC20", "RC5",
          "NECext", "NEC42", "NEC42ext", "RC5X", "RC6", "Kaseikyo", "RCA", "Pioneer"]
RAW = 0xFF

# Standard button names. The firmware has the same list (jx::lab::IrKey). Index = id.
STD = ["Power", "Vol+", "Vol-", "Mute", "Ch+", "Ch-", "Input", "Up", "Down", "Left", "Right", "OK",
       "Back", "Exit", "Home", "Menu", "Info", "Guide", "Settings",
       "0", "1", "2", "3", "4", "5", "6", "7", "8", "9",
       "Play", "Pause", "Play/Pause", "Stop", "Rewind", "Fast fwd", "Prev", "Next", "Record",
       "Red", "Green", "Yellow", "Blue", "Netflix", "YouTube", "Prime Video", "Subtitles", "Last ch",
       "Sleep", "Aspect", "Text", "Apps", "Power on", "Power off"]

SYN = {
    "power": "Power", "pwr": "Power", "power_toggle": "Power", "on_off": "Power", "onoff": "Power", "standby": "Power",
    "power_on": "Power on", "poweron": "Power on", "on": "Power on",
    "power_off": "Power off", "poweroff": "Power off", "off": "Power off",
    "vol_up": "Vol+", "vol+": "Vol+", "volume_up": "Vol+", "volup": "Vol+", "vol_plus": "Vol+",
    "vol_dn": "Vol-", "vol_down": "Vol-", "vol-": "Vol-", "volume_down": "Vol-", "voldown": "Vol-", "vol_minus": "Vol-",
    "mute": "Mute",
    "ch_next": "Ch+", "ch_up": "Ch+", "ch+": "Ch+", "channel_up": "Ch+", "chup": "Ch+",
    "ch_prev": "Ch-", "ch_dn": "Ch-", "ch_down": "Ch-", "ch-": "Ch-", "channel_down": "Ch-", "chdown": "Ch-",
    "input": "Input", "source": "Input", "tv/av": "Input", "tv_av": "Input", "av": "Input", "inputs": "Input",
    "up": "Up", "down": "Down", "left": "Left", "right": "Right",
    "ok": "OK", "enter": "OK", "select": "OK",
    "back": "Back", "return": "Back", "exit": "Exit",
    "home": "Home", "smart": "Home", "smart_hub": "Home", "menu": "Menu",
    "info": "Info", "display": "Info", "guide": "Guide", "epg": "Guide",
    "settings": "Settings", "tools": "Settings", "options": "Settings", "option": "Settings", "setup": "Settings",
    "play": "Play", "pause": "Pause", "play_pause": "Play/Pause", "playpause": "Play/Pause", "stop": "Stop",
    "rewind": "Rewind", "rew": "Rewind", "fast_ba": "Rewind", "fast_back": "Rewind", "rw": "Rewind",
    "fast_forward": "Fast fwd", "forward": "Fast fwd", "fast_fo": "Fast fwd", "ff": "Fast fwd", "fwd": "Fast fwd",
    "prev": "Prev", "previous": "Prev", "skip_back": "Prev", "next": "Next", "skip_fwd": "Next",
    "record": "Record", "rec": "Record",
    "red": "Red", "green": "Green", "yellow": "Yellow", "blue": "Blue",
    "netflix": "Netflix", "youtube": "YouTube", "prime_video": "Prime Video", "prime": "Prime Video",
    "amazon": "Prime Video",
    "subtitle": "Subtitles", "subtitles": "Subtitles", "cc": "Subtitles",
    "pre_ch": "Last ch", "prech": "Last ch", "recall": "Last ch", "last": "Last ch", "flashback": "Last ch",
    "sleep": "Sleep", "aspect": "Aspect", "ratio": "Aspect", "text": "Text", "teletext": "Text", "ttx": "Text",
    "apps": "Apps",
}
for d in range(10):
    SYN[str(d)] = str(d)

UNIVERSAL = ["Power", "Vol+", "Vol-", "Mute", "Ch+", "Ch-"]


def norm_button(name):
    k = name.strip().lower().replace(" ", "_")
    return SYN.get(k, name.strip().replace("_", " ")[:20])


def parse_ir(path):
    """Yield (button name, signal tuple). Signal = ("p", proto, addr, cmd) or ("r", freq, durations tuple)."""
    with open(path, encoding="utf-8", errors="replace") as f:
        text = f.read()
    for block in re.split(r"\n#.*", text):
        kv = {}
        for line in block.splitlines():
            if ":" in line and not line.startswith("#"):
                k, v = line.split(":", 1)
                kv[k.strip().lower()] = v.strip()
        if "name" not in kv or "type" not in kv:
            continue
        try:
            if kv["type"] == "parsed":
                proto = kv.get("protocol", "")
                if proto not in PROTOS:
                    continue
                a = int.from_bytes(bytes(int(x, 16) for x in kv["address"].split()), "little")
                c = int.from_bytes(bytes(int(x, 16) for x in kv["command"].split()), "little")
                yield kv["name"], ("p", PROTOS.index(proto), a, c)
            elif kv["type"] == "raw":
                freq = int(float(kv.get("frequency", "38000")))
                d = [int(x) for x in kv["data"].split()]
                if len(d) < 2 or len(d) > 1024 or not (10000 <= freq <= 100000) or min(d) <= 0:
                    continue
                d = [min(x, 65535) for x in d]
                yield kv["name"], ("r", freq, tuple(d))
        except (KeyError, ValueError):
            continue


def tidy_model(stem, brand):
    s = stem.replace("_", " ").strip()
    if s.lower() == brand.replace("_", " ").lower():
        return "Generic"
    if s.lower().startswith(brand.lower()) and len(s) > len(brand) + 1:
        s = s[len(brand):].strip(" -_")
    return (s or stem)[:30]


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    root = sys.argv[1]
    try:
        import subprocess
        commit = subprocess.run(["git", "-C", root, "rev-parse", "HEAD"], capture_output=True, text=True).stdout.strip()
    except OSError:
        commit = ""
    commit = commit or "unknown"
    here = os.path.dirname(os.path.abspath(__file__))
    out = os.path.normpath(os.path.join(here, "..", "..", "firmware", "components", "jx_lab", "ir_db_data.cpp"))

    strings = OrderedDict()   # text -> offset
    pool = bytearray()

    def sid(t):
        if t not in strings:
            strings[t] = len(pool)
            pool.extend(t.encode("utf-8") + b"\0")
        return strings[t]

    names = OrderedDict((n, i) for i, n in enumerate(STD))  # button name -> id
    sigs = OrderedDict()   # signal tuple -> index
    raw = []               # uint16 pool
    raw_off = {}

    def sig_id(s):
        if s not in sigs:
            sigs[s] = len(sigs)
            if s[0] == "r" and s[2] not in raw_off:
                raw_off[s[2]] = len(raw)
                raw.extend(s[2])
        return sigs[s]

    cats, brands, sets, btns = [], [], [], []
    universal = []  # (cat, key, [sig ids])
    total_files = 0
    for folder, label in CATEGORIES:
        d = os.path.join(root, folder)
        if not os.path.isdir(d):
            print("missing", d)
            continue
        cat_i = len(cats)
        first_brand = len(brands)
        key_count = {k: Counter() for k in UNIVERSAL}
        for brand in sorted(os.listdir(d), key=str.lower):
            bd = os.path.join(d, brand)
            if not os.path.isdir(bd):
                continue
            files = []
            for dp, _, fs in os.walk(bd):
                files += [os.path.join(dp, f) for f in fs if f.lower().endswith(".ir")]
            seen = set()
            bsets = []
            for p in sorted(files, key=str.lower):
                total_files += 1
                bl = OrderedDict()
                for n, s in parse_ir(p):
                    nn = norm_button(n)
                    if nn not in bl:
                        bl[nn] = s
                if not bl:
                    continue
                key = tuple(sorted(bl.items()))
                if key in seen:
                    continue
                seen.add(key)
                bsets.append((tidy_model(os.path.splitext(os.path.basename(p))[0], brand), bl))
            if not bsets:
                continue
            brands.append((sid(brand.replace("_", " ")), len(sets), len(bsets), cat_i))
            for model, bl in bsets:
                first = len(btns)
                for nn, s in bl.items():
                    if nn not in names:
                        names[nn] = len(names)
                    btns.append((names[nn], sig_id(s)))
                    if nn in key_count:
                        key_count[nn][s] += 1
                sets.append((sid(model), first, len(bl), len(brands) - 1))
        cats.append((sid(label), first_brand, len(brands) - first_brand))
        for k in UNIVERSAL:
            if key_count[k]:
                order = [sig_id(s) for s, _ in sorted(key_count[k].items(), key=lambda kv: -kv[1])]
                universal.append((cat_i, STD.index(k), order))

    assert len(sigs) < 65536 and len(names) < 65536 and len(raw) < 2**31
    name_off = [sid(n) for n in names]

    L = []
    w = L.append
    w("// GENERATED by tools/ir/gen_irdb.py from Flipper-IRDB (https://github.com/Lucaslhm/Flipper-IRDB),")
    w("// CC0 1.0 Universal (public domain). Do not edit by hand: re-run the script.")
    w("// Flipper-IRDB commit: %s" % commit)
    w("// %d files, %d categories, %d brands, %d remotes, %d buttons, %d distinct signals, %d raw timings." %
      (total_files, len(cats), len(brands), len(sets), len(btns), len(sigs), len(raw)))
    w('#include "jx_irdb.h"')
    w("namespace jx::lab::irdb {")
    w("const char kStr[] =")
    chunk = pool.decode("utf-8")
    parts = chunk.split("\0")[:-1]
    line = ""
    for t in parts:
        esc = t.replace("\\", "\\\\").replace('"', '\\"')
        piece = '"%s\\0"' % esc
        if len(line) + len(piece) > 110:
            w("    " + line)
            line = ""
        line += piece
    if line:
        w("    " + line)
    w(";")

    def arr(decl, items, per=8):
        w(decl + " = {")
        for i in range(0, len(items), per):
            w("    " + " ".join(items[i:i + per]))
        w("};")

    arr("const uint32_t kNames[%d]" % len(name_off), ["%d," % x for x in name_off], 16)
    arr("const Cat kCats[%d]" % len(cats), ["{%d, %d, %d}," % c for c in cats], 4)
    arr("const Brand kBrands[%d]" % len(brands), ["{%d, %d, %d, %d}," % b for b in brands], 4)
    arr("const Set kSets[%d]" % len(sets), ["{%d, %d, %d, %d}," % s for s in sets], 4)
    arr("const Btn kBtns[%d]" % len(btns), ["{%d, %d}," % b for b in btns], 8)
    sig_items = []
    for s in sigs:
        if s[0] == "p":
            sig_items.append("{%d, 0, 0x%X, 0x%X}," % (s[1], s[2], s[3]))
        else:
            sig_items.append("{0xFF, %d, %d, %d}," % (len(s[2]), raw_off[s[2]], s[1]))
    arr("const Sig kSigs[%d]" % len(sigs), sig_items, 4)
    arr("const uint16_t kRaw[%d]" % max(1, len(raw)), ["%d," % x for x in (raw or [0])], 16)
    uni_list = []
    uni_hdr = []
    for cat_i, key, order in universal:
        uni_hdr.append("{%d, %d, %d, %d}," % (cat_i, key, len(uni_list), len(order)))
        uni_list += order
    arr("const Uni kUni[%d]" % len(uni_hdr), uni_hdr, 4)
    arr("const uint16_t kUniSigs[%d]" % len(uni_list), ["%d," % x for x in uni_list], 16)
    w("const Db kDb = {kStr, kNames, %d, kCats, %d, kBrands, %d, kSets, %d, kBtns, %d, kSigs, %d, kRaw, kUni, %d, kUniSigs};" %
      (len(name_off), len(cats), len(brands), len(sets), len(btns), len(sigs), len(uni_hdr)))
    w("}  // namespace jx::lab::irdb")
    with open(out, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(L) + "\n")

    flash = (len(pool) + 4 * len(name_off) + 6 * len(cats) + 8 * len(brands) + 12 * len(sets) + 4 * len(btns) +
             12 * len(sigs) + 2 * len(raw) + 8 * len(uni_hdr) + 2 * len(uni_list))
    print("wrote %s" % out)
    print("files %d, brands %d, remotes %d, buttons %d, names %d, signals %d (raw timings %d), ~%d KB flash" %
          (total_files, len(brands), len(sets), len(btns), len(names), len(sigs), len(raw), flash // 1024))
    for c, (s, fb, nb) in enumerate(cats):
        print("  %-16s %3d brands" % (list(strings.keys())[list(strings.values()).index(s)], nb))
    return 0


if __name__ == "__main__":
    sys.exit(main())
