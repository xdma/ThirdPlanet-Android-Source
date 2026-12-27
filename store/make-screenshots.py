#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""The store's phone screenshots: the app as it is, on an emulator at 1080x1920 (Play takes no side longer than twice the
other). The piece is Sakura Rain, so no picture shows an album's name; nor the pages that name an instrument or a maker (SEQ, LEAD, CHORDS).   python3 store/make-screenshots.py SERIAL
The app must be installed; its data on the emulator is wiped. The screen's size is put back at the end."""
import os, struct, sys, time, zlib
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, os.path.join(HERE, '..', 'tools'))
from ui import Ui, PKG
u = Ui(sys.argv[1]); out = os.path.join(HERE, 'screenshots'); os.makedirs(out, exist_ok=True)
if not sys.argv[1].startswith('emulator-'): sys.exit('an emulator only: this wipes the app\'s data')
def demo(c): u.sh('am broadcast -a com.android.systemui.demo -e command ' + c)
def shot(name): f = os.path.join(out, f'phone-{name}.png'); u.shot(f); opaque(f); print(name, flush=True)
def opaque(f):
    """Play wants 24-bit PNG files; Android writes 32-bit ones."""
    b = open(f, 'rb').read(); w, h, depth, kind = struct.unpack('>2I2B', b[16:26])
    if (depth, kind) != (8, 6): return
    i = 8; data = b''
    while i < len(b):
        n, t = struct.unpack('>I4s', b[i:i + 8]); data += b[i + 8:i + 8 + n] if t == b'IDAT' else b''; i += n + 12
    raw = zlib.decompress(data); n = w * 4; up = bytearray(n); rows = bytearray()
    for y in range(h):
        k = raw[y * (n + 1)]; r = bytearray(raw[y * (n + 1) + 1:(y + 1) * (n + 1)])
        if k == 1:
            for x in range(4, n): r[x] = r[x] + r[x - 4] & 255
        elif k == 2:
            for x in range(n): r[x] = r[x] + up[x] & 255
        elif k == 3:
            for x in range(n): r[x] = r[x] + ((r[x - 4] if x > 3 else 0) + up[x] >> 1) & 255
        elif k == 4:
            for x in range(n):
                a, c = (r[x - 4], up[x - 4]) if x > 3 else (0, 0); e = up[x]; p = a + e - c; q = abs(p - a), abs(p - e), abs(p - c)
                r[x] = r[x] + (a if q[0] <= q[1] and q[0] <= q[2] else e if q[1] <= q[2] else c) & 255
        up = r; rgb = bytearray(w * 3); rgb[0::3], rgb[1::3], rgb[2::3] = r[0::4], r[1::4], r[2::4]
        rows += b'\1' + rgb[:3] + bytes(p - q & 255 for p, q in zip(rgb[3:], rgb))
    def part(t, d): return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d))
    open(f, 'wb').write(b'\x89PNG\r\n\x1a\n' + part(b'IHDR', struct.pack('>2I5B', w, h, 8, 2, 0, 0, 0)) + part(b'IDAT', zlib.compress(bytes(rows), 9)) + part(b'IEND', b''))
try:
    u.sh(f'am force-stop {PKG}; pm clear {PKG}; pm grant {PKG} android.permission.POST_NOTIFICATIONS; wm size 1080x1920; wm density 420; settings put system accelerometer_rotation 0; settings put system user_rotation 0; settings put global sysui_demo_allowed 1')
    demo('enter'); demo('clock -e hhmm 1200'); demo('battery -e level 100 -e plugged false'); demo('notifications -e visible false'); demo('network -e wifi show -e level 4 -e mobile hide')
    time.sleep(2); u.start(); n = u.find('Piece ', exact=False); u.sh('input tap %d %d' % u.centre(n)); time.sleep(1); u.tap('Sakura Rain'); time.sleep(1.5); u.tap('Play'); time.sleep(35)
    shot('1-sky')
    for i, p in enumerate(('LAYERS', 'PATTERN', 'SPACE'), 2): u.page(p); time.sleep(1.5); shot(f'{i}-{p.lower()}')
    u.page('SKY'); u.sh('settings put system user_rotation 1'); time.sleep(4); shot('5-landscape'); u.tap('Play')
finally:
    demo('exit'); u.sh('settings put system user_rotation 0; wm size reset; wm density reset')
