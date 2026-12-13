"""Read a device file back over the link (jx.py port) and compare it with a local file: python -I tools/linkget_cmp.py <local> <device path>"""
import sys, re, zlib, time, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__))); import jx
local, path = sys.argv[1], sys.argv[2]
p = jx.open_port(); data = b''; tag = 10; t0 = time.time()
while True:
    jx.send(p, '#%d get "%s" %d 16384' % (tag, path, len(data))); buf = b''
    while True:
        buf += p.read(65536); m = re.search(rb'#%d (ok bin (\d+) ([0-9a-f]{8})\n|err [^\n]*)' % tag, buf)
        if m: break
    if m.group(0).startswith(b'#%d err' % tag): print(m.group(0)); sys.exit(2)
    n = int(m.group(2)); s = m.end()
    while len(buf) - s < n: buf += p.read(65536)
    chunk = buf[s:s + n]; assert '%08x' % zlib.crc32(chunk) == m.group(3).decode(), 'crc'
    data += chunk; tag = tag % 900 + 10
    if n == 0: break
ref = open(local, 'rb').read()
print('read %d bytes in %.1f s: %s' % (len(data), time.time() - t0, 'IDENTICAL' if data == ref else 'DIFFERENT'))
sys.exit(0 if data == ref else 1)
