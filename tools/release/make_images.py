#!/usr/bin/env python3
"""Checks the built firmware and merges it into the two full-flash release images.

    python -I tools/release/make_images.py --builds DIR --version 0.3.0 --out OUTDIR

DIR holds one folder per app (moth, menu, school, studio), each a copy of that app's ESP-IDF build folder with at
least flasher_args.json, the app .bin, bootloader/bootloader.bin and partition_table/partition-table.bin (menu also
ota_data_initial.bin). The folders may also be named fw-<app> (how actions/download-artifact names them).

Nothing here is guessed: every offset comes from the build's flasher_args.json (what `idf.py flash` and
tools/fw.ps1 `flash menu` / `flash moth` write, via flash_args) or from firmware/partitions*.csv, and the SCHOOL and
STUDIO offsets are cross-checked against tools/fw.ps1, which is how the owner flashes them.

Writes OUTDIR/moth-os-lite-<ver>.bin and OUTDIR/moth-os-dualboot-<ver>.bin: raw images for offset 0x0, made with
`esptool merge-bin` WITHOUT padding to the flash size. The gaps between parts are 0xFF (that erases nvs at 0x9000),
and each image ends where its last app ends, well before the sys partition (/data), which is never touched.
"""
import argparse
import csv
import hashlib
import json
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
APPS = ("moth", "menu", "school", "studio")
# Which partition table each app is built for, and which of its partitions it runs from (by subtype).
SLOT = {
    "moth": ("partitions_lite.csv", "factory"),
    "menu": ("partitions.csv", "factory"),
    "school": ("partitions.csv", "ota_0"),
    "studio": ("partitions.csv", "ota_1"),
}


def fail(msg):
    print(f"::error::{msg}")
    sys.exit(1)


def num(s):
    s = s.strip().upper()
    mult = 1
    if s.endswith("K"):
        s, mult = s[:-1], 1024
    elif s.endswith("M"):
        s, mult = s[:-1], 1024 * 1024
    return int(s, 0) * mult


def read_table(name):
    """firmware/<name> -> {partition name: {type, subtype, offset, size}}. Offsets must be explicit."""
    parts = {}
    with open(os.path.join(ROOT, "firmware", name), newline="") as f:
        for row in csv.reader(f):
            if not row or row[0].strip().startswith("#"):
                continue
            row = [c.strip() for c in row]
            if len(row) < 5 or not row[3] or not row[4]:
                fail(f"{name}: every partition needs an explicit offset and size: {row}")
            parts[row[0]] = {"type": row[1], "subtype": row[2], "offset": num(row[3]), "size": num(row[4])}
    return parts


def by_subtype(table, subtype):
    hits = [p for p in table.values() if p["subtype"] == subtype]
    if len(hits) != 1:
        fail(f"expected one partition with subtype {subtype}, found {len(hits)}")
    return hits[0]


def fw_ps1_offsets():
    """The SCHOOL/STUDIO offsets tools/fw.ps1 flashes to."""
    text = open(os.path.join(ROOT, "tools", "fw.ps1"), encoding="utf-8-sig").read()
    m = re.search(r"\$offsets\s*=\s*@\{([^}]*)\}", text)
    if not m:
        fail("tools/fw.ps1: $offsets table not found")
    return {k: int(v, 16) for k, v in re.findall(r"(\w+)\s*=\s*'(0x[0-9A-Fa-f]+)'", m.group(1))}


def app_dir(builds, app):
    for name in (app, f"fw-{app}", f"firmware-{app}"):
        d = os.path.join(builds, name)
        if os.path.isfile(os.path.join(d, "flasher_args.json")):
            return d
    fail(f"no build for {app} in {builds} (looked for flasher_args.json in {app}/, fw-{app}/, firmware-{app}/)")


def load_build(builds, app):
    d = app_dir(builds, app)
    with open(os.path.join(d, "flasher_args.json")) as f:
        fa = json.load(f)
    files = {int(off, 16): os.path.join(d, path) for off, path in fa["flash_files"].items()}
    for off, path in files.items():
        if not os.path.isfile(path):
            fail(f"{app}: flasher_args.json lists {path} at {off:#x}, but the file is missing")
    return {
        "dir": d,
        "settings": fa["flash_settings"],
        "files": files,
        "app": (int(fa["app"]["offset"], 16), os.path.join(d, fa["app"]["file"])),
        "bootloader": (int(fa["bootloader"]["offset"], 16), os.path.join(d, fa["bootloader"]["file"])),
        "ptable": (int(fa["partition-table"]["offset"], 16), os.path.join(d, fa["partition-table"]["file"])),
        "otadata": (int(fa["otadata"]["offset"], 16), os.path.join(d, fa["otadata"]["file"])) if "otadata" in fa else None,
    }


def check_layout(parts, table, label):
    """parts: [(offset, path, what)]. No overlaps, nothing past 8 MB, nothing reaching sys (/data)."""
    parts = sorted(parts)
    for (o1, p1, w1), (o2, _, w2) in zip(parts, parts[1:]):
        if o1 + os.path.getsize(p1) > o2:
            fail(f"{label}: {w1} ({o1:#x} + {os.path.getsize(p1):#x}) overlaps {w2} at {o2:#x}")
    end = parts[-1][0] + os.path.getsize(parts[-1][1])
    sys_off = table["sys"]["offset"]
    if end > sys_off:
        fail(f"{label}: image ends at {end:#x}, past the sys partition at {sys_off:#x}; it would overwrite /data")
    return end


def merge(esptool, settings, parts, out):
    cmd = list(esptool) + ["--chip", "esp32s3", "merge-bin", "-o", out,
                           "--flash-mode", settings["flash_mode"],
                           "--flash-freq", settings["flash_freq"],
                           "--flash-size", settings["flash_size"]]
    for off, path, _ in sorted(parts):
        cmd += [f"{off:#x}", path]
    print("+ " + " ".join(cmd), flush=True)
    subprocess.run(cmd, check=True)


def verify(out, parts, end):
    """The merged file must hold every part byte for byte at its offset (the bootloader's header may differ:
    merge-bin writes the flash settings into it and fixes its checksum/hash), 0xFF in the gaps, and end at `end`."""
    data = open(out, "rb").read()
    if len(data) != end:
        fail(f"{out}: {len(data):#x} bytes, expected {end:#x} (no padding to the flash size)")
    covered = 0
    for off, path, what in sorted(parts):
        blob = open(path, "rb").read()
        got = data[off:off + len(blob)]
        if what == "bootloader":
            if len(got) != len(blob) or got[0] != 0xE9:
                fail(f"{out}: bootloader at {off:#x} is not an ESP image")
        elif got != blob:
            fail(f"{out}: {what} at {off:#x} differs from {path}")
        if any(b != 0xFF for b in data[covered:off]):
            fail(f"{out}: gap {covered:#x}..{off:#x} is not 0xFF")
        covered = off + len(blob)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--builds", required=True)
    ap.add_argument("--version", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--esptool", default=f"{sys.executable} -m esptool",
                    help="command that runs esptool v5 (default: this Python's esptool module)")
    a = ap.parse_args()
    if not re.fullmatch(r"[0-9A-Za-z.+-]+", a.version):
        fail(f"bad version {a.version!r}")
    esptool = a.esptool.split()
    tables = {n: read_table(n) for n in ("partitions.csv", "partitions_lite.csv")}
    b = {app: load_build(a.builds, app) for app in APPS}
    ok = True

    # 1. Every app fits its own slot, and every build's settings are safe to flash.
    print(f"{'app':8}{'image':>12}{'slot':>8}{'offset':>11}{'size':>11}{'free':>11}")
    for app in APPS:
        tname, subtype = SLOT[app]
        slot = by_subtype(tables[tname], subtype)
        size = os.path.getsize(b[app]["app"][1])
        free = slot["size"] - size
        print(f"{app:8}{size:>12}{subtype:>8}{slot['offset']:>#11x}{slot['size']:>#11x}{free:>11}")
        if size > slot["size"]:
            print(f"::error::{app}: {os.path.basename(b[app]['app'][1])} is {size} bytes, its {subtype} slot "
                  f"in {tname} is {slot['size']} bytes")
            ok = False
        if b[app]["settings"]["flash_mode"] == "qio":
            print(f"::error::{app}: flash_mode qio in flasher_args.json (the Cardputer boot-loops with qio)")
            ok = False
        if b[app]["settings"]["flash_size"] != "8MB":
            print(f"::error::{app}: flash_size {b[app]['settings']['flash_size']}, expected 8MB")
            ok = False
    if not ok:
        sys.exit(1)

    # 2. Offsets agree between the build, the partition tables and fw.ps1.
    for app in ("moth", "menu"):
        tname, subtype = SLOT[app]
        slot = by_subtype(tables[tname], subtype)
        if b[app]["app"][0] != slot["offset"]:
            fail(f"{app}: build puts the app at {b[app]['app'][0]:#x}, {tname} says {slot['offset']:#x}")
        pt_off = b[app]["ptable"][0]
        boot_off, boot_path = b[app]["bootloader"]
        if boot_off + os.path.getsize(boot_path) > pt_off:
            fail(f"{app}: bootloader ({os.path.getsize(boot_path)} bytes at {boot_off:#x}) runs into the "
                 f"partition table at {pt_off:#x}")
    ps1 = fw_ps1_offsets()
    for app in ("school", "studio"):
        slot = by_subtype(tables["partitions.csv"], SLOT[app][1])
        if ps1.get(app) != slot["offset"]:
            fail(f"{app}: tools/fw.ps1 flashes to {ps1.get(app, 0):#x}, partitions.csv says {slot['offset']:#x}")
    ota = [p for p in tables["partitions.csv"].values() if p["subtype"] == "ota" and p["type"] == "data"]
    if ota and (not b["menu"]["otadata"] or b["menu"]["otadata"][0] != ota[0]["offset"]):
        fail("menu: partitions.csv has otadata but the menu build does not flash ota_data_initial.bin there")
    # The dual-boot edition needs the menu's own routing bootloader (apps/menu/bootloader_components), not the
    # standard one; its log tag "janus" is in no standard bootloader.
    if b"janus\0" not in open(b["menu"]["bootloader"][1], "rb").read():
        fail("menu: bootloader/bootloader.bin is not the routing bootloader (no 'janus' tag in it)")
    if b"janus\0" in open(b["moth"]["bootloader"][1], "rb").read():
        fail("moth: bootloader/bootloader.bin looks like the routing bootloader; Lite needs the standard one")

    # 3. Merge. Lite = everything moth's `idf.py flash` writes. Dual boot = everything menu's `idf.py flash` writes
    # (= fw.ps1 flash menu: routing bootloader, table, otadata, menu) + SCHOOL and STUDIO at their slots
    # (= fw.ps1 flash school studio).
    def what(build, off):
        for k in ("bootloader", "ptable", "otadata", "app"):
            if build[k] and build[k][0] == off:
                return {"ptable": "partition table"}.get(k, k)
        return "image"

    lite = [(off, p, what(b["moth"], off)) for off, p in b["moth"]["files"].items()]
    dual = [(off, p, what(b["menu"], off)) for off, p in b["menu"]["files"].items()]
    dual = [(o, p, "menu" if w == "app" else w) for o, p, w in dual]
    for app in ("school", "studio"):
        dual.append((by_subtype(tables["partitions.csv"], SLOT[app][1])["offset"], b[app]["app"][1], app))
    if b["moth"]["settings"] != b["menu"]["settings"]:
        fail(f"moth and menu builds use different flash settings: {b['moth']['settings']} / {b['menu']['settings']}")

    os.makedirs(a.out, exist_ok=True)
    for label, table, parts, settings in (
            ("lite", tables["partitions_lite.csv"], lite, b["moth"]["settings"]),
            ("dualboot", tables["partitions.csv"], dual, b["menu"]["settings"])):
        end = check_layout(parts, table, label)
        out = os.path.join(a.out, f"moth-os-{label}-{a.version}.bin")
        merge(esptool, settings, parts, out)
        verify(out, parts, end)
        digest = hashlib.sha256(open(out, "rb").read()).hexdigest()
        print(f"\n{os.path.basename(out)}: {end:#x} bytes, sha256 {digest}")
        print(f"  flash settings: {settings}")
        for off, path, w in sorted(parts):
            print(f"  {off:#09x}  {w:16} {os.path.getsize(path):>9}  {os.path.relpath(path, a.builds)}")
        nvs, sysp = table["nvs"], table["sys"]
        print(f"  erases nvs {nvs['offset']:#x}+{nvs['size']:#x} (0xFF gap); keeps sys {sysp['offset']:#x}+"
              f"{sysp['size']:#x} (image ends {sysp['offset'] - end:#x} bytes before it)")


if __name__ == "__main__":
    main()
