#!/usr/bin/env python3
"""Moth OS dev tool: talks to the Cardputer on the USB serial port (MOTH_PORT or --port, default COM7).

  python tools/jx.py log [secs] [--reset]        print device output for N seconds (optionally reset first)
  python tools/jx.py cmd "<line>" [secs]         send a console command, print the reply
  python tools/jx.py shot out.png [--x3] [--game]  screenshot -> PNG (also writes out_x3.png with --x3; --game: a running game)
  python tools/jx.py keys ENTER DOWN "a" ...     inject keys (each arg: NAME or NAME+mod, e.g. UP, a+shift)
  python tools/jx.py type "hello"                inject text
"""
import base64, os, struct, sys, time, zlib
import serial

# Serial port: set MOTH_PORT (e.g. COM5 or /dev/ttyACM0), or pass --port <name> before the command.
PORT = os.environ.get('MOTH_PORT', 'COM7')
if len(sys.argv) > 2 and sys.argv[1] == '--port':
    PORT = sys.argv[2]
    del sys.argv[1:3]


def open_port():
    for _ in range(40):
        try:
            p = serial.Serial()
            p.port, p.baudrate, p.timeout = PORT, 115200, 0.05
            p.dtr = False  # asserting RTS on open would reset the ESP32-S3 (USB-Serial-JTAG)
            p.rts = False
            p.open()
            return p
        except serial.SerialException:
            time.sleep(0.25)
    raise SystemExit('cannot open ' + PORT)


def reset(p):
    # USB-Serial-JTAG hard reset (same sequence as esptool), then reopen.
    p.dtr = False
    p.rts = True
    time.sleep(0.1)
    p.rts = False
    p.close()
    time.sleep(0.4)
    return open_port()


def read_for(p, secs, stop=None):
    out = b''
    t = time.time()
    while time.time() - t < secs:
        out += p.read(65536)
        if stop and stop(out):
            break
    return out


def send(p, line):
    p.reset_input_buffer()
    p.write((line + '\n').encode())
    p.flush()


def png(path, w, h, rgb):
    raw = b''.join(b'\x00' + rgb[y * w * 3:(y + 1) * w * 3] for y in range(h))
    def chunk(t, d):
        c = t + d
        return struct.pack('>I', len(d)) + c + struct.pack('>I', zlib.crc32(c) & 0xffffffff)
    data = b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) \
        + chunk(b'IDAT', zlib.compress(raw, 9)) + chunk(b'IEND', b'')
    open(path, 'wb').write(data)


def grab_blob(p, tag, timeout=8):
    buf = read_for(p, timeout, stop=lambda b: b'@@END' in b[b.find(('@@' + tag).encode()):] if ('@@' + tag).encode() in b else False)
    s = buf.find(('@@' + tag).encode())
    if s < 0:
        raise SystemExit('no @@%s in reply:\n%s' % (tag, buf.decode('utf-8', 'replace')[-2000:]))
    e = buf.find(b'@@END', s)
    head, _, body = buf[s:e].partition(b'\n')
    return head.decode().split()[1:], base64.b64decode(b''.join(body.split()))


def cmd_shot(args):
    paths = [a for a in args if not a.startswith('--')]
    path = paths[0] if paths else 'shot.png'
    p = open_port()
    send(p, 'game shot' if '--game' in args else 'shot')  # --game: a running STUDIO game (its frame is not in the framebuffer)
    meta, data = grab_blob(p, 'SHOT')
    w, h = int(meta[0]), int(meta[1])
    rgb = bytearray(w * h * 3)
    for i in range(w * h):
        v = data[2 * i] | (data[2 * i + 1] << 8)
        r, g, b = (v >> 11) & 31, (v >> 5) & 63, v & 31
        rgb[3 * i:3 * i + 3] = bytes(((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)))
    png(path, w, h, bytes(rgb))
    if '--x3' in args:
        W, H = w * 3, h * 3
        big = bytearray(W * H * 3)
        for y in range(H):
            sy = y // 3
            row = b''.join(bytes(rgb[3 * (sy * w + x // 3):3 * (sy * w + x // 3) + 3]) for x in range(W))
            big[y * W * 3:(y + 1) * W * 3] = row
        png(path.replace('.png', '_x3.png'), W, H, bytes(big))
    print('saved', path)


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return
    c, args = sys.argv[1], sys.argv[2:]
    if c == 'log':
        p = open_port()
        if '--reset' in args:
            p = reset(p)
        secs = float(next((a for a in args if a[0].isdigit()), 5))
        sys.stdout.write(read_for(p, secs).decode('utf-8', 'replace'))
    elif c == 'cmd':
        p = open_port()
        send(p, args[0])
        secs = float(args[1]) if len(args) > 1 else 1.0
        sys.stdout.write(read_for(p, secs).decode('utf-8', 'replace'))
    elif c == 'shot':
        cmd_shot(args)
    elif c == 'keys':
        p = open_port()
        for a in args:
            name, *mods = a.split('+')
            send(p, 'key %s %s' % (name, ' '.join(mods)))
            time.sleep(0.12)
        sys.stdout.write(read_for(p, 0.3).decode('utf-8', 'replace'))
    elif c == 'type':
        p = open_port()
        send(p, 'type "%s"' % args[0])
        sys.stdout.write(read_for(p, 0.5).decode('utf-8', 'replace'))
    else:
        print(__doc__)


if __name__ == '__main__':
    main()
