"""Replay a PC-simulator script (tools/sim/scripts/*.txt) on the real device over serial (lead only).
  python -I tools/replay.py tools/sim/scripts/calc_basic.txt [outdir] [--app N]
--app N: press digit N + ENTER on the home screen first (the app's place on the carousel), since `open` in a
script just means "the app is open". Setup commands (time, nosd, novalid, face, ls, cat, subtitle) are skipped:
the device uses its real clock, card and theme. Screenshots go to outdir (default shots/replay) as dev_<name>.png.
"""
import os, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import jx

NAMES = {'ENTER': ('ENTER', []), 'ESC': ('ESC', []), 'BACK': ('BKSP', []), 'DEL': ('BKSP', ['fn']),
         'TAB': ('TAB', []), 'UP': ('UP', []), 'DOWN': ('DOWN', []), 'LEFT': ('LEFT', []), 'RIGHT': ('RIGHT', []),
         'G0': ('G0', []), 'G0LONG': ('G0', ['long']), 'SPACE': ('SPACE', [])}


_posted = [None]


def posted(p):
    import re
    for _ in range(3):
        jx.send(p, 'fps')
        r = jx.read_for(p, 1.0, stop=lambda b: b'fps=' in b).decode('utf-8', 'replace')
        m = re.search(r'posted=(\d+)', r)
        if m:
            return int(m.group(1))
    return None


def key(p, spec):
    mods = []
    while '+' in spec[1:-1] and spec.split('+')[0].lower() in ('shift', 'fn', 'ctrl', 'alt', 'opt'):
        m, spec = spec.split('+', 1)
        mods.append(m.lower())
    if spec in NAMES:
        name, extra = NAMES[spec]
        mods += extra
    elif len(spec) >= 2 and spec[0] == 'F' and spec[1:].isdigit():
        name = spec
    else:
        name = spec
    # Flow control: wait for this command's reply before the next one. The S3's USB serial can lose a command
    # sent while the device is busy replying; with no reply in 1.5 s it is sent again.
    # Only resend when the device's key counter shows the press never arrived (a lost reply must not double it).
    before = posted(p)
    for attempt in range(3):
        jx.send(p, 'key %s %s' % (name, ' '.join(mods)))
        r = jx.read_for(p, 1.5, stop=lambda b: b'ok' in b or b'err' in b)
        if b'ok' in r or b'err' in r:
            return
        if posted(p) != before:
            return
        print('  key %s did not arrive, resending' % name)


def shot(p, path):
    for attempt in range(4):  # a late key reply or log line can land inside the image data: drain and retry
        jx.read_for(p, 0.25)
        try:
            jx.send(p, 'shot')
            meta, data = jx.grab_blob(p, 'SHOT')
            if len(data) == int(meta[0]) * int(meta[1]) * 2:
                break
        except Exception as e:
            print('  shot retry (%s)' % str(e)[:60])
    else:
        print('  shot FAILED', path)
        return
    w, h = int(meta[0]), int(meta[1])
    rgb = bytearray(w * h * 3)
    for i in range(w * h):
        v = data[2 * i] | (data[2 * i + 1] << 8)
        r, g, b = (v >> 11) & 31, (v >> 5) & 63, v & 31
        rgb[3 * i:3 * i + 3] = bytes(((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)))
    jx.png(path, w, h, bytes(rgb))
    print('shot', path)


def main():
    args = [a for a in sys.argv[1:]]
    app = None
    if '--app' in args:
        i = args.index('--app')
        app = args[i + 1]
        del args[i:i + 2]
    script = args[0]
    out = args[1] if len(args) > 1 else 'shots/replay'
    os.makedirs(out, exist_ok=True)
    p = jx.open_port()
    opened = False
    for ln, line in enumerate(open(script, encoding='utf-8'), 1):
        line = line.strip()
        if not line or line.startswith('#'):
            continue
        cmd, _, arg = line.partition(' ')
        if cmd == 'open':
            if not opened and app:
                key(p, app)
                time.sleep(0.3)
                key(p, 'ENTER')
            elif opened and app:  # reopen after leaving
                key(p, 'ENTER')
            time.sleep(0.6)
            opened = True
        elif cmd == 'key':
            rep = 1
            if ' x' in arg and arg.rsplit(' x', 1)[1].isdigit():
                arg, n = arg.rsplit(' x', 1)
                rep = int(n)
            for _ in range(rep):
                key(p, arg)
        elif cmd == 'type':
            for ch in arg:  # one key at a time: the console tokenizer would eat quotes and spaces
                key(p, 'SPACE' if ch == ' ' else ch)
        elif cmd == 'wait':
            time.sleep(max(0.05, int(arg) / 1000.0))
        elif cmd in ('shot', 'shotnow'):
            time.sleep(0.4 if cmd == 'shot' else 0)
            shot(p, os.path.join(out, 'dev_%s.png' % arg))
        elif cmd == 'echo':
            print(arg)
        else:
            pass  # setup commands are simulator-only
    print('replayed', script)


if __name__ == '__main__':
    main()
