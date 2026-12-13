"""Copy a PC file onto the Cardputer over the JXL1 link (CRC-checked put, then optional read-back).

    python -I tools/linkcp.py <local file> "<device path>" [--port COM7] [--verify]

The device writes <path>.part and renames it over <path> only when size and CRC match, so a failed copy leaves the
old file alone. --verify reads the whole file back over the link and compares it byte for byte.
"""
import argparse
import os
import sys
import time
import zlib

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), 'tests'))
import link_test as lt  # noqa: E402


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('src')
    ap.add_argument('dst')
    ap.add_argument('--port', default=os.environ.get('MOTH_PORT', 'COM7'))
    ap.add_argument('--verify', action='store_true')
    a = ap.parse_args()
    data = open(a.src, 'rb').read()
    L = lt.Link(lt.SerialPort(a.port))
    parent = a.dst.rsplit('/', 1)[0]
    if parent.count('/') > 1:  # /sd/x/... : make sure the folder exists (mkdir on an existing folder is ok)
        L.cmd('mkdir "%s"' % parent)
    t0 = time.time()
    L.put_file(a.dst, data)
    dt = time.time() - t0
    print('put %d bytes in %.1f s (%.0f KB/s), crc %08x' % (len(data), dt, len(data) / 1024 / max(dt, 0.001),
                                                          zlib.crc32(data)))
    if a.verify:
        t0 = time.time()
        back = L.get_file(a.dst, chunk=16384)
        dt = time.time() - t0
        print('read back %d bytes in %.1f s: %s' % (len(back), dt, 'IDENTICAL' if back == data else 'DIFFERENT'))
        if back != data:
            sys.exit(1)


if __name__ == '__main__':
    main()
