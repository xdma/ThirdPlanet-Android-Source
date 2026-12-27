#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Draws the store's icon (512x512, from app/src/main/res/drawable/ic_fore.xml) and feature graphic (1024x500) as PNG files.
   python3 store/make-graphics.py       Standard library only; the same files every time."""
import math, os, random, re, struct, zlib
HERE = os.path.dirname(os.path.abspath(__file__))
GROUND, CREAM, DIM, RED = (5, 5, 5), (0xEF, 0xE6, 0xD2), (0x80, 0x79, 0x6B), (0xE2, 0x55, 0x3F)

class Picture:
    def __init__(self, w, h): self.w, self.h = w, h; self.p = [[list(GROUND) for _ in range(w)] for _ in range(h)]
    def ring(self, x, y, r, c, width=0.0, a=1.0):
        """A disc of radius r, or with a width the line of a circle; edges by distance."""
        o = r + width / 2
        for j in range(max(0, int(y - o - 1)), min(self.h, int(y + o + 2))):
            for i in range(max(0, int(x - o - 1)), min(self.w, int(x + o + 2))):
                d = math.hypot(i + .5 - x, j + .5 - y); k = (width / 2 + .5 - abs(d - r)) if width else (r + .5 - d); k = max(0.0, min(1.0, k)) * a
                if k > 0: q = self.p[j][i]; q[:] = [q[n] + (c[n] - q[n]) * k for n in range(3)]
    def line(self, x0, y0, x1, y1, c, width, a=1.0):
        L = math.hypot(x1 - x0, y1 - y0)
        for j in range(max(0, int(min(y0, y1) - 2)), min(self.h, int(max(y0, y1) + 3))):
            for i in range(max(0, int(min(x0, x1) - 2)), min(self.w, int(max(x0, x1) + 3))):
                t = max(0, min(1, ((i + .5 - x0) * (x1 - x0) + (j + .5 - y0) * (y1 - y0)) / L / L)); d = math.hypot(i + .5 - x0 - t * (x1 - x0), j + .5 - y0 - t * (y1 - y0))
                k = max(0.0, min(1.0, width / 2 + .5 - d)) * a
                if k > 0: q = self.p[j][i]; q[:] = [q[n] + (c[n] - q[n]) * k for n in range(3)]
    def save(self, name, alpha=False):
        rows = b''.join(b'\0' + b''.join(bytes(int(v + .5) for v in q) + (b'\xff' if alpha else b'') for q in r) for r in self.p)
        def part(t, d): return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d))
        open(os.path.join(HERE, name), 'wb').write(b'\x89PNG\r\n\x1a\n' + part(b'IHDR', struct.pack('>2I5B', self.w, self.h, 8, 6 if alpha else 2, 0, 0, 0)) + part(b'IDAT', zlib.compress(rows, 9)) + part(b'IEND', b''))

def icon():
    """The launcher's icon as a round mask shows it: the middle 72 of its 108 units."""
    s = open(os.path.join(HERE, '../app/src/main/res/drawable/ic_fore.xml')).read(); k = 512 / 72; g = Picture(512, 512)
    for e in re.findall(r'<path (.*?)/>', s, re.S):
        def attr(n): m = re.search('android:%s="([^"]+)"' % n, e); return m and m[1]
        c = attr('strokeColor') or attr('fillColor'); c = tuple(int(c[i:i + 2], 16) for i in (3, 5, 7)); w = float(attr('strokeWidth') or 0) * k
        for x, y, dx, r in re.findall(r'M([\d.]+),([\d.]+)m-([\d.]+),0a([\d.]+)', attr('pathData')): g.ring((float(x) - 18) * k, (float(y) - 18) * k, float(r) * k, c, w)
    g.save('icon-512.png', alpha=True)

def feature():
    """The SKY page's own signs: a planet, its orbits, the steps of a sequence, a walk from chord to chord."""
    g = Picture(1024, 500); rnd = random.Random(3); x, y = 512, 262
    for _ in range(170): g.ring(rnd.uniform(0, 1024), rnd.uniform(0, 500), rnd.choice((.5, .6, .8, 1.2)), CREAM, a=rnd.uniform(.15, .6))
    for r, a in ((118, .8), (182, .5), (262, .32), (360, .2), (480, .12)): g.ring(x, y, r, DIM, 1.4, a)
    for i in range(16):
        t = math.radians(i * 22.5 - 90); on = i in (0, 3, 4, 6, 9, 11, 12, 14); g.ring(x + 150 * math.cos(t), y + 150 * math.sin(t), 5 if on else 2.4, RED if i == 3 else CREAM, a=1 if on else .5)
    g.ring(x, y, 84, CREAM, 3); g.ring(x, y, 50, CREAM)
    for r, t, s, c in ((182, -38, 13, RED), (262, 160, 9, CREAM), (360, 18, 11, CREAM), (360, 200, 6, DIM), (480, -14, 8, DIM), (480, 171, 10, CREAM)): t = math.radians(t); g.ring(x + r * math.cos(t), y + r * math.sin(t), s, c)
    walk = [(40, 92), (150, 62), (262, 84), (374, 44), (512, 58), (640, 36), (760, 78), (880, 52), (984, 88)]
    for (a, b), (c, d) in zip(walk, walk[1:]): g.line(a, b, c, d, DIM, 1.4, .6)
    for i, (a, b) in enumerate(walk): g.ring(a, b, 6 if i == 4 else 4, RED if i == 4 else CREAM)
    g.save('feature-1024x500.png')

icon(); feature()
