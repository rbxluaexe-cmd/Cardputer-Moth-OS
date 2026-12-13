#!/usr/bin/env python3
"""JANUS Link (JXL1) protocol test. Python 3.11, standard library only.

Against the simulator (start tools/sim/linksim/build/Release/linksim.exe first):
    python -I tools/tests/link_test.py                       (TCP 127.0.0.1:7878)
    python -I tools/tests/link_test.py --tcp 127.0.0.1:7878
Against the device (lead only, it opens the serial port):
    python -I tools/tests/link_test.py --port COM7

Works in a scratch folder (default /sd/janus/linktest, or /data/linktest without a card) that it creates and
removes again; nothing outside it is written or deleted. --base picks another folder. On the device it also sets
the clock to the PC's time (keeping the device's time zone) and plays a built-in ringtone for ~0.3 s
(--no-sound skips that). --drive finally sends "drive" (the device restarts into USB drive mode).
"""
import argparse, json, os, random, socket, sys, time, zlib


# ------------------------------------------------------------------ transports
class TcpPort:
    def __init__(self, hostport):
        host, _, port = hostport.rpartition(':')
        self.s = socket.create_connection((host or '127.0.0.1', int(port)), timeout=5)
        self.s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)

    def write(self, b):
        self.s.sendall(b)

    def read(self, timeout):
        self.s.settimeout(max(timeout, 0.001))
        try:
            d = self.s.recv(65536)
        except (socket.timeout, TimeoutError):
            return b''
        if not d:
            raise ConnectionError('connection closed')
        return d

    def close(self):
        self.s.close()


class SerialPort:
    """pyserial when it is installed (same settings as tools/jx.py), else a ctypes (Windows) / termios port.
    DTR and RTS stay low: raising RTS resets the ESP32-S3 through its USB-Serial-JTAG."""

    def __init__(self, name):
        self.p = self.h = self.fd = None
        try:
            import serial  # optional
            p = serial.Serial()
            p.port, p.baudrate, p.timeout = name, 115200, 0
            p.dtr = False
            p.rts = False
            p.open()
            self.p = p
            return
        except ImportError:
            pass
        if os.name == 'nt':
            self._open_win(name)
        else:
            self._open_posix(name)

    def _open_win(self, name):
        import ctypes
        from ctypes import wintypes
        k = ctypes.WinDLL('kernel32', use_last_error=True)
        k.CreateFileW.restype = wintypes.HANDLE
        h = k.CreateFileW('\\\\.\\' + name, 0xC0000000, 0, None, 3, 0, None)
        if h in (None, wintypes.HANDLE(-1).value):
            raise OSError('cannot open %s (error %d)' % (name, ctypes.get_last_error()))

        class DCB(ctypes.Structure):
            _fields_ = [('DCBlength', wintypes.DWORD), ('BaudRate', wintypes.DWORD), ('flags', wintypes.DWORD),
                        ('wReserved', wintypes.WORD), ('XonLim', wintypes.WORD), ('XoffLim', wintypes.WORD),
                        ('ByteSize', ctypes.c_ubyte), ('Parity', ctypes.c_ubyte), ('StopBits', ctypes.c_ubyte),
                        ('XonChar', ctypes.c_char), ('XoffChar', ctypes.c_char), ('ErrorChar', ctypes.c_char),
                        ('EofChar', ctypes.c_char), ('EvtChar', ctypes.c_char), ('wReserved1', wintypes.WORD)]

        class TIMEOUTS(ctypes.Structure):
            _fields_ = [(n, wintypes.DWORD) for n in ('ReadIntervalTimeout', 'ReadTotalTimeoutMultiplier',
                                                      'ReadTotalTimeoutConstant', 'WriteTotalTimeoutMultiplier',
                                                      'WriteTotalTimeoutConstant')]
        dcb = DCB()
        dcb.DCBlength = ctypes.sizeof(DCB)
        k.GetCommState(h, ctypes.byref(dcb))
        dcb.BaudRate, dcb.ByteSize, dcb.Parity, dcb.StopBits = 115200, 8, 0, 0
        dcb.flags = 0x0001  # fBinary; fDtrControl = fRtsControl = DISABLE, no flow control
        if not k.SetCommState(h, ctypes.byref(dcb)):
            raise OSError('SetCommState failed (%d)' % ctypes.get_last_error())
        k.EscapeCommFunction(h, 6)  # CLRDTR
        k.EscapeCommFunction(h, 4)  # CLRRTS
        self.h, self.k, self.ct, self.TIMEOUTS, self.wt = h, k, ctypes, TIMEOUTS, wintypes
        self._timeout_ms = None

    def _open_posix(self, name):
        import termios, fcntl
        fd = os.open(name, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
        a = termios.tcgetattr(fd)
        a[0] = a[1] = a[3] = 0
        a[2] = termios.CS8 | termios.CREAD | termios.CLOCAL
        termios.tcsetattr(fd, termios.TCSANOW, a)
        self.fd = fd

    def write(self, b):
        if self.p:
            self.p.write(b)
            self.p.flush()
        elif self.h:
            n = self.wt.DWORD()
            if not self.k.WriteFile(self.h, b, len(b), self.ct.byref(n), None) or n.value != len(b):
                raise OSError('serial write failed')
        else:
            mv = memoryview(b)
            while mv:
                try:
                    k = os.write(self.fd, mv)
                    mv = mv[k:]
                except BlockingIOError:
                    time.sleep(0.001)

    def read(self, timeout):
        if self.p:
            self.p.timeout = timeout
            first = self.p.read(1)
            return first + self.p.read(self.p.in_waiting) if first else b''
        if self.h:
            ms = max(1, int(timeout * 1000))
            if ms != self._timeout_ms:
                t = self.TIMEOUTS(0xFFFFFFFF, 0xFFFFFFFF, ms, 0, 5000)  # return what is there, wait <= ms for 1 byte
                self.k.SetCommTimeouts(self.h, self.ct.byref(t))
                self._timeout_ms = ms
            buf = self.ct.create_string_buffer(65536)
            n = self.wt.DWORD()
            self.k.ReadFile(self.h, buf, 65536, self.ct.byref(n), None)
            return buf.raw[:n.value]
        import select
        r, _, _ = select.select([self.fd], [], [], timeout)
        return os.read(self.fd, 65536) if r else b''

    def close(self):
        if self.p:
            self.p.close()
        elif self.h:
            self.k.CloseHandle(self.h)
        else:
            os.close(self.fd)


# ------------------------------------------------------------------ protocol client
class LinkError(Exception):
    def __init__(self, code, msg):
        super().__init__('%s %s' % (code, msg))
        self.code = code


class Link:
    def __init__(self, port):
        self.port = port
        self.buf = b''
        self.tag = random.randint(100, 9000)
        self.ignored = []  # untagged / foreign lines seen (log output, classic console replies)

    def next_tag(self):
        self.tag = self.tag % 99999 + 1
        return self.tag

    def _fill(self, deadline):
        left = deadline - time.time()
        if left <= 0:
            raise TimeoutError('no reply in time')
        self.buf += self.port.read(min(left, 0.2))

    def line(self, deadline):
        while b'\n' not in self.buf:
            self._fill(deadline)
        ln, _, self.buf = self.buf.partition(b'\n')
        return ln.rstrip(b'\r').decode('utf-8', 'replace')

    def raw(self, n, deadline):
        while len(self.buf) < n:
            self._fill(deadline)
        d, self.buf = self.buf[:n], self.buf[n:]
        return d

    def send_line(self, text):
        self.port.write(text.encode('utf-8') + b'\n')

    def wait(self, tag, timeout=10.0, data=None):
        """Lines of `tag` until the final one. Returns (kind, rest): kind 'ok' / 'bin' (rest = bytes).
        '+ ...' data lines go to `data`; 'ack' lines are returned as ('ack', n)."""
        deadline = time.time() + timeout
        pre = '#%d ' % tag
        while True:
            ln = self.line(deadline)
            if not ln.startswith(pre):
                self.ignored.append(ln)
                continue
            body = ln[len(pre):]
            if body.startswith('+ '):
                if data is not None:
                    data.append(json.loads(body[2:]))
                continue
            if body.startswith('ack '):
                return 'ack', int(body[4:])
            if body.startswith('err '):
                code, _, msg = body[4:].partition(' ')
                raise LinkError(code, msg)
            if body.startswith('ok bin '):
                f = body[7:].split()
                n, crc = int(f[0]), int(f[1], 16)
                payload = self.raw(n, deadline + 5)
                if zlib.crc32(payload) != crc:
                    raise LinkError('crc', 'frame crc mismatch')
                return 'bin', (payload, f[2:])
            if body == 'ok' or body.startswith('ok '):
                rest = body[3:]
                return 'ok', (json.loads(rest) if rest[:1] in ('{', '[') else rest)
            raise LinkError('proto', 'unexpected line %r' % ln)

    def cmd(self, text, timeout=10.0, data=None):
        t = self.next_tag()
        self.send_line('#%d %s' % (t, text))
        kind, v = self.wait(t, timeout, data)
        return v

    # high level
    def hello(self):
        return self.cmd('hello')

    def ls(self, path):
        out = []
        self.cmd('ls %s' % q(path), data=out)
        return out

    def get_file(self, path, chunk=32768):
        out, off = bytearray(), 0
        while True:
            t = self.next_tag()
            self.send_line('#%d get %s %d %d' % (t, q(path), off, chunk))
            kind, (payload, _) = self.wait(t, 15)
            if not payload:
                return bytes(out)
            out += payload
            off += len(payload)

    def put_file(self, path, data, crc=None, stop_after=None):
        crc = zlib.crc32(data) if crc is None else crc
        t = self.next_tag()
        self.send_line('#%d put %s %d %08x' % (t, q(path), len(data), crc))
        kind, ready = self.wait(t, 15)
        assert kind == 'ok' and ready.startswith('ready '), ready
        chunk = int(ready.split()[1])
        sent = 0
        while sent < len(data):
            if stop_after is not None and sent >= stop_after:
                return self.wait(t, 15)  # abandoned: the device must give up by itself
            piece = data[sent:sent + chunk]
            self.port.write(piece)
            sent += len(piece)
            kind, v = self.wait(t, 15)
            assert kind == 'ack' and v == sent, (kind, v, sent)
        kind, v = self.wait(t, 15)
        assert kind == 'ok', (kind, v)
        return v


def q(path):
    return '"' + path.replace('\\', '\\\\').replace('"', '\\"') + '"'


# ------------------------------------------------------------------ tests
class Runner:
    def __init__(self):
        self.n = self.fail = 0

    def check(self, cond, what):
        self.n += 1
        if not cond:
            self.fail += 1
            print('  FAIL', what)
        return cond

    def expect_err(self, fn, code, what):
        try:
            fn()
            self.check(False, '%s: expected err %s, got ok' % (what, code))
        except LinkError as e:
            self.check(e.code == code, '%s: expected err %s, got %s' % (what, code, e))


def names(entries):
    return {e['n']: e for e in entries}


def rm_tree(L, path):
    for e in L.ls(path):
        p = path + '/' + e['n']
        if e['d']:
            rm_tree(L, p)
        else:
            L.cmd('rm %s' % q(p))
    L.cmd('rm %s' % q(path))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--tcp', default='127.0.0.1:7878', help='simulator address (default 127.0.0.1:7878)')
    ap.add_argument('--port', help='serial port of the device, e.g. COM7 (instead of --tcp)')
    ap.add_argument('--base', help='scratch folder (default /sd/janus/linktest, /data/linktest without a card)')
    ap.add_argument('--big', type=int, default=300 * 1024, help='size of the big upload (default 300 KB)')
    ap.add_argument('--no-sound', action='store_true', help='skip play/stop')
    ap.add_argument('--drive', action='store_true', help='finally send "drive" (device restarts into USB drive mode)')
    a = ap.parse_args()
    sys.stdout.reconfigure(errors='backslashreplace')

    port = SerialPort(a.port) if a.port else TcpPort(a.tcp)
    L = Link(port)
    R = Runner()
    rnd = random.Random(1234)
    if a.port:
        time.sleep(0.3)
        L.buf += port.read(0.2)  # drop whatever the device printed before
        L.buf = b''

    print('hello')
    h = L.hello()
    print('  ', h)
    R.check(h.get('proto') == 1, 'proto == 1')
    for k in ('app', 'ver', 'heap', 'bat_mv', 'bat_pct', 'usb', 'sd', 'time', 'time_valid', 'tz'):
        R.check(k in h, 'hello has %s' % k)
    has_sd = h.get('sd') == 1
    base = a.base or ('/sd/janus/linktest' if has_sd else '/data/linktest')
    root = '/' + base.split('/')[1]
    print('  scratch folder', base)

    print('ls / and df')
    top = names(L.ls('/'))
    R.check('data' in top and top['data']['d'] == 1, 'ls / lists data')
    R.check(('sd' in top) == has_sd, 'ls / lists sd only with a card')
    df = L.cmd('df')
    R.check(df['data'] and df['data']['total'] >= df['data']['free'] > 0, 'df data')
    R.check((df['sd'] is not None) == has_sd, 'df sd null without a card')

    # clean leftovers of an aborted run (only inside the scratch folder)
    parent, _, leaf = base.rpartition('/')
    try:
        if leaf in names(L.ls(parent)):
            rm_tree(L, base)
    except LinkError as e:
        if e.code != 'notfound':
            raise

    print('mkdir')
    sub = base + '/sub dir/deeper'
    R.check(L.cmd('mkdir %s' % q(sub)) == '', 'mkdir with parents')
    R.check(L.cmd('mkdir %s' % q(sub)) == '', 'mkdir again is ok')
    R.check('deeper' in names(L.ls(base + '/sub dir')), 'mkdir created the folder')

    print('put / get')
    small = b'JANUS link test\n' * 6
    big = bytes(rnd.getrandbits(8) for _ in range(a.big))
    files = {
        base + '/small.txt': small,
        base + '/empty.bin': b'',
        base + '/big.bin': big,
        base + '/sub dir/Caf\u00e9 \u00e0 l\u2019\u00e9t\u00e9 \u00f1 \u00dc \u03a9\u0151.txt': 'gr\u00fc\u00dfe \u00e8 \u00e9\n'.encode() * 50,
    }
    speeds = {}
    for p, d in files.items():
        t0 = time.time()
        r = L.put_file(p, d)
        dt = time.time() - t0
        R.check(r == {'size': len(d)}, 'put %s -> %s' % (p, r))
        t0 = time.time()
        back = L.get_file(p)
        dt2 = time.time() - t0
        R.check(back == d, 'get %s returns the same %d bytes (got %d)' % (p, len(d), len(back)))
        if len(d) >= 100000:
            speeds[p] = (len(d) / dt / 1024, len(d) / dt2 / 1024)
    for p, (up, down) in speeds.items():
        print('   %s: put %.0f KB/s, get %.0f KB/s' % (p, up, down))
    listing = names(L.ls(base))
    R.check(listing.get('big.bin', {}).get('s') == len(big), 'ls shows the big file size')
    R.check(listing.get('empty.bin', {}).get('s') == 0, 'ls shows the empty file')
    R.check(listing.get('sub dir', {}).get('d') == 1, 'ls shows the folder')
    accent = [n for n in names(L.ls(base + '/sub dir')) if n.startswith('Caf')]
    R.check(accent == ['Caf\u00e9 \u00e0 l\u2019\u00e9t\u00e9 \u00f1 \u00dc \u03a9\u0151.txt'], 'accented name round-trips: %r' % accent)
    # a get past the end returns 0 bytes; a short read before the end is allowed (client loops until n = 0)
    t = L.next_tag()
    L.send_line('#%d get %s %d 100' % (t, q(base + '/small.txt'), len(small) + 5))
    R.check(L.wait(t)[1][0] == b'', 'get past the end returns n = 0')
    R.check(L.put_file(base + '/small.txt', small[::-1]) == {'size': len(small)}, 'put over an existing file')
    R.check(L.get_file(base + '/small.txt') == small[::-1], 'overwrite took effect')
    R.check(L.put_file(base + '/small.txt', small) == {'size': len(small)}, 'put back')

    print('crc failure keeps the old file')
    R.expect_err(lambda: L.put_file(base + '/small.txt', b'X' * 5000, crc=0x12345678), 'crc', 'put with a wrong crc')
    R.check(L.get_file(base + '/small.txt') == small, 'old file intact after the crc failure')
    R.check(not any(n.endswith('.part') for n in names(L.ls(base))), 'no .part left after the crc failure')

    print('abandoned upload (waits for the 3 s device timeout)')
    t0 = time.time()
    R.expect_err(lambda: L.put_file(base + '/small.txt', b'Y' * 20000, stop_after=4096), 'timeout', 'abandoned put')
    waited = time.time() - t0
    R.check(2.5 < waited < 8, 'timeout after about 3 s (%.1f s)' % waited)
    R.check(L.get_file(base + '/small.txt') == small, 'old file intact after the abandoned upload')
    R.check(not any(n.endswith('.part') for n in names(L.ls(base))), 'no .part left after the abandoned upload')

    print('mv / rm')
    R.check(L.cmd('mv %s %s' % (q(base + '/small.txt'), q(base + '/sub dir/moved.txt'))) == '', 'mv into a folder')
    R.check('small.txt' not in names(L.ls(base)), 'mv removed the old name')
    R.check(L.get_file(base + '/sub dir/moved.txt') == small, 'moved file content')
    R.expect_err(lambda: L.cmd('mv %s %s' % (q(base + '/big.bin'), q(base + '/empty.bin'))), 'exists', 'mv onto a file')
    R.expect_err(lambda: L.cmd('mv %s %s' % (q(base + '/nope'), q(base + '/nope2'))), 'notfound', 'mv a missing file')
    other = '/data/x' if root == '/sd' else '/sd/x'
    if has_sd:
        R.expect_err(lambda: L.cmd('mv %s %s' % (q(base + '/big.bin'), q(other))), 'badarg', 'mv across volumes')
    R.expect_err(lambda: L.cmd('mkdir %s' % q(base + '/big.bin')), 'exists', 'mkdir over a file')
    R.expect_err(lambda: L.cmd('rm %s' % q(base + '/sub dir')), 'exists', 'rm a folder that is not empty')
    R.expect_err(lambda: L.cmd('rm %s' % q(base + '/nope')), 'notfound', 'rm a missing file')
    R.expect_err(lambda: L.get_file(base + '/nope'), 'notfound', 'get a missing file')
    R.expect_err(lambda: L.cmd('ls %s' % q(base + '/big.bin')), 'badarg', 'ls a file')

    print('path rules')
    for bad in ('/sd/../x', '/data/../../etc', '/etc', '', '/', '/sdcard/x', '/data//x', '/data/x/', '/data/./x',
                '/sd/a\\..\\..\\b', 'C:/Windows', '/data/x:y', '/data/..', 'data/x'):
        R.expect_err(lambda b=bad: L.cmd('get %s 0 10' % q(b)), 'denied', 'get %r denied' % bad)
    R.expect_err(lambda: L.cmd('put %s 1 00000000' % q('/sd/../evil')), 'denied', 'put escape denied')
    R.expect_err(lambda: L.cmd('ls %s' % q('/data/..')), 'denied', 'ls /data/.. denied')
    R.expect_err(lambda: L.cmd('rm %s' % q('/data')), 'denied', 'rm a root denied')
    R.expect_err(lambda: L.cmd('frobnicate'), 'unknown', 'unknown command')
    R.expect_err(lambda: L.cmd('ls "/data'), 'badarg', 'unterminated quote')
    R.expect_err(lambda: L.cmd('get %s x 10' % q(base + '/big.bin')), 'badarg', 'bad number')
    R.expect_err(lambda: L.cmd('ls %s' % q('/data/' + 'a' * 1100)), 'toolong', 'line over 1024 bytes')

    print('interleaved output is ignored')
    before = len(L.ignored)
    t1, t2 = L.next_tag(), L.next_tag()
    # a classic console command (untagged reply lines) and two tagged commands sent back to back
    L.port.write(('help\n#%d hello\n#%d ls %s\n' % (t1, t2, q(base))).encode())
    R.check(L.wait(t1)[1].get('proto') == 1, 'hello after an untagged command')
    out = []
    L.wait(t2, data=out)
    R.check('big.bin' in names(out), 'pipelined ls answered')
    R.check(len(L.ignored) > before, 'untagged lines were seen and ignored (%d)' % (len(L.ignored) - before))

    print('shot, ring list, time, sound')
    t = L.next_tag()
    L.send_line('#%d shot' % t)
    kind, (pix, extra) = L.wait(t, 15)
    R.check(kind == 'bin' and extra == ['240', '135'] and len(pix) == 240 * 135 * 2, 'shot is 240x135 RGB565')
    rings = []
    rc = L.cmd('ring list', data=rings)
    R.check(rc['count'] == len(rings) > 0 and all(r['key'].startswith('built-in:') and r['name'] for r in rings),
            'ring list (%d)' % len(rings))
    now = int(time.time())
    tr = L.cmd('time %d %s' % (now, q(h['tz'])))
    R.check(abs(tr['time'] - now) <= 2 and tr['tz'] == h['tz'], 'time set: %s' % tr)
    h2 = L.hello()
    R.check(abs(h2['time'] - now) <= 3 and h2['time_valid'] == 1, 'hello shows the new time')
    R.expect_err(lambda: L.cmd('time 12'), 'badarg', 'time before 2025 refused')
    if not a.no_sound and rings:
        R.check(L.cmd('play %s' % q(rings[0]['key'])) == '', 'play a built-in')
        time.sleep(0.3)
        R.check(L.cmd('stop') == '', 'stop')
    R.expect_err(lambda: L.cmd('play %s' % q(base + '/nope.wav')), 'notfound', 'play a missing file')

    print('clean up')
    rm_tree(L, base)
    try:
        gone = leaf not in names(L.ls(parent))
    except LinkError:
        gone = True
    R.check(gone, 'scratch folder removed')
    R.check(L.hello()['proto'] == 1, 'still answering')

    if a.drive:
        print('drive')
        R.check(L.cmd('drive') == '', 'drive answered ok')

    print('%d checks, %d failed; %d untagged lines ignored' % (R.n, R.fail, len(L.ignored)))
    port.close()
    return 1 if R.fail else 0


if __name__ == '__main__':
    sys.exit(main())
