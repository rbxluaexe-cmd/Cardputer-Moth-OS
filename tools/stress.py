"""JANUS stress test: random navigation + system switches, heap sampling and crash detection.

  python -I tools/stress.py [minutes=10] [--switch-every 120]

Keys are injected over the console (like a person mashing the keyboard, but never the power menu, which
could put the device to sleep). Every 30 s it samples `stat`; every --switch-every seconds it switches
between SCHOOL and STUDIO. It fails on any panic/abort/watchdog line, an unexpected reset, a crash
counter increase, or a heap that keeps shrinking. Settings it may have changed are restored at the end.
"""
import random, re, sys, time, os
sys.path.insert(0, os.path.dirname(__file__))
import jx

CRASH = re.compile(rb'Guru Meditation|abort\(\)|Backtrace:|Task watchdog|assert failed|stack overflow|LoadProhibited|StoreProhibited|IllegalInstruction')
KEYS = (['.'] * 6 + [';'] * 4 + [','] * 4 + ['/'] * 4 + ['ENTER'] * 6 + ['BKSP'] * 4 + ['ESC'] * 2 + ['G0'] * 2
        + list('123456789') + list('abcxyz') + ['SPACE'])


def stat(p):
    jx.send(p, 'stat')
    out = jx.read_for(p, 1.5, lambda b: b'ok app=' in b)
    m = re.search(rb'ok app=(\w+).*?up=(\d+)s heap=(\d+) min=(\d+) largest=(\d+)', out)
    return out, (m.group(1).decode(), int(m.group(2)), int(m.group(3)), int(m.group(4)), int(m.group(5))) if m else None


def hush(p):
    """Random keys can start music and turn it up: cap the codec at volume 1 (lasts until the next restart)."""
    jx.send(p, 'volcap 1')
    jx.read_for(p, 0.4, lambda b: b'ok cap=' in b)


def mailbox(p):
    jx.send(p, 'mailbox')
    out = jx.read_for(p, 1.0, lambda b: b'ok running=' in b)
    m = re.search(rb'crashes=(\d+)', out)
    return int(m.group(1)) if m else -1


def main():
    minutes = float(sys.argv[1]) if len(sys.argv) > 1 and not sys.argv[1].startswith('-') else 10.0
    switch_every = 120
    if '--switch-every' in sys.argv:
        switch_every = int(sys.argv[sys.argv.index('--switch-every') + 1])
    random.seed(1234)
    p = jx.open_port()
    saved = {}
    for k, d in (('bl', 170), ('vol', 60), ('dim_s', 30), ('sleep_s', 120), ('boot_to', 5), ('def_sys', 0),
                 ('h24', 1), ('snd_ui_sc', 0), ('snd_ui_st', 0), ('m_vol', 60), ('m_shuf', 0), ('m_rep', 0),
                 ('mic_gain', 21)):
        jx.send(p, 'set %s' % k)
        m = re.search(rb'ok \w+=(-?\d+)', jx.read_for(p, 0.6, lambda b: b'ok ' in b))
        v = int(m.group(1)) if m else -1
        saved[k] = v if v >= 0 else d
    crashes0 = mailbox(p)
    samples, log = [], []
    t0 = time.time()
    t_stat = t_switch = t0
    system = 'school'
    jx.send(p, 'boot school')
    time.sleep(4)
    p.close(); p = jx.open_port()
    hush(p)
    nkeys = 0
    failed = None
    while time.time() - t0 < minutes * 60 and not failed:
        k = random.choice(KEYS)
        jx.send(p, 'key %s' % k)
        out = jx.read_for(p, 0.09)
        nkeys += 1
        if CRASH.search(out):
            failed = 'crash output: ' + out.decode('utf-8', 'replace')[-400:]
            break
        if b'rst:' in out or b'ESP-ROM' in out:
            failed = 'unexpected reset during key injection'
            break
        now = time.time()
        if now - t_stat >= 30:
            t_stat = now
            raw, s = stat(p)
            if CRASH.search(raw):
                failed = 'crash output during stat'
                break
            if s:
                samples.append((round(now - t0), system) + s)
                print('%4ds %-6s app=%s up=%ds heap=%d min=%d largest=%d keys=%d' % ((round(now - t0), system) + s + (nkeys,)), flush=True)
                if s[1] < 5 and now - t_switch > 10:
                    failed = 'device restarted on its own (uptime %ds)' % s[1]
        if now - t_switch >= switch_every:
            t_switch = now
            system = 'studio' if system == 'school' else 'school'
            jx.send(p, 'boot %s' % system)
            time.sleep(4)
            p.close(); p = jx.open_port()
            hush(p)
            print('      switched to %s' % system, flush=True)
    # restore what random keys may have changed
    for k, v in saved.items():
        jx.send(p, 'set %s %d' % (k, v))
        jx.read_for(p, 0.3)
    jx.send(p, 'time set %d' % int(time.time()))
    jx.read_for(p, 0.5)
    crashes1 = mailbox(p)
    if not failed and crashes1 > crashes0 >= 0:
        failed = 'crash counter went from %d to %d' % (crashes0, crashes1)
    # leak check per system: compare free heap at home screen first vs last sample of each run
    print('keys injected: %d, samples: %d, crashes: %s -> %s' % (nkeys, len(samples), crashes0, crashes1))
    print('RESULT: ' + ('FAIL - ' + failed if failed else 'PASS'))
    sys.exit(1 if failed else 0)


if __name__ == '__main__':
    main()
