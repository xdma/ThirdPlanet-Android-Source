#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Plays for a while and looks at the app's health: underruns, load, memory, threads, frames.   tools/soak.py SERIAL [seconds]"""
import os, re, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ui import Ui, PKG
u = Ui(sys.argv[1]); secs = int(sys.argv[2]) if len(sys.argv) > 2 else 50
def sound():
    u.page('SYSTEM'); t = next((n['text'] for n in u.nodes() if 'heard after' in n['text']), '?'); return t
def health():
    m = u.sh(f'dumpsys meminfo {PKG}'); p = u.alive(); g = re.search(r'TOTAL(?: PSS)?:?\s+(\d+)', m); h = re.search(r'Native Heap\s+(\d+)', m)
    return int(g[1]) // 1024 if g else -1, int(h[1]) // 1024 if h else -1, int(re.sub(r'\D', '', u.sh(f'ls /proc/{p}/task | wc -l')) or -1)
u.start(); n = u.find('Play'); 
if not n['on']: u.tap('Play')
time.sleep(3); a = sound(); u.page('SKY'); u.sh(f'dumpsys gfxinfo {PKG} reset'); m0 = health(); time.sleep(secs / 2)
u.page('LAYERS'); u.page('SKY'); time.sleep(secs / 2); g = u.sh(f'dumpsys gfxinfo {PKG}'); m1 = health(); b = sound(); u.tap('Play')
print('before:', a, m0); print('after: ', b, m1)
print('frames:', *[x.strip() for x in g.split('\n') if re.match(r'(Total frames|Janky frames|50th|90th|99th)', x.strip())][:5], sep='\n  ')
