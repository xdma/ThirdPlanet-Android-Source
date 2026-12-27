#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""The screen recording that Google Play asks for with the foreground service type mediaPlayback, about 30 seconds: Play, Home,
it plays on in the background, the notification, Stop, silence. Nothing is uploaded.      python3 store/fgs-video.py SERIAL [APK]

First install the APK made out of the bundle:   adb -s SERIAL install -r dist/ThirdPlanet-Android-<version>.apk
The script wants that very file on the device (its SHA-256 is compared), plays Sakura Rain, checks each step by what Android
itself says, and leaves dist/fgs-<version>-<device>.mp4. It changes the piece that is open on the device: save a session first
if you want to keep it. Android's screenrecord has NO SOUND; for a video with sound see store/FGS-VIDEO.md."""
import glob, hashlib, os, re, subprocess, sys, time
HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.join(HERE, '..'); sys.path.insert(0, os.path.join(ROOT, 'tools'))
from ui import Ui, PKG, ADB
V = re.search(r'versionName = "(.+)"', open(os.path.join(ROOT, 'app', 'build.gradle.kts'), encoding='utf-8').read())[1]
u = Ui(sys.argv[1]); apk = sys.argv[2] if len(sys.argv) > 2 else os.path.join(ROOT, 'dist', f'ThirdPlanet-Android-{V}.apk')
uid = re.search(r'uid:(\d+)', u.sh(f'pm list packages -U {PKG}')); path = re.search(r'package:(\S+)', u.sh(f'pm path {PKG}'))
if not uid or u.sh(f'sha256sum {path[1]}').split()[0] != hashlib.sha256(open(apk, 'rb').read()).hexdigest():
    sys.exit(f'the app on the device is not {os.path.basename(apk)}: install that file first')
print(f'on the device: {os.path.basename(apk)}, the same file')
if int(u.sh('getprop ro.build.version.sdk')) >= 33 and 'POST_NOTIFICATIONS: granted=true' not in u.sh(f'dumpsys package {PKG}'):
    sys.exit('allow the app its notifications first (Settings, Apps, Third Planet): without them there is no Stop to show')

def sounding(): return 'state:started' in u.sh(f'dumpsys audio | grep "u/pid:{uid[1]}/"')
def playing(): return bool(u.find('Play')['on'])                  # (on the screen the output is always open, for the pads: there Play says it)
def service(): return 'isForeground=true' in u.sh(f'dumpsys activity services {PKG}')
def step(ok, what):
    print(f'{time.time() - t0:5.1f} s  {"ok  " if ok else "BAD "} {what}', flush=True); bad.append(what) if not ok else None
bad = []; t0 = time.time()
u.sh('input keyevent WAKEUP; cmd statusbar collapse'); u.start()
if playing(): u.tap('Play'); time.sleep(1)
u.page('SKY'); n = u.find('Piece ', exact=False)
if n['desc'] != 'Piece, Sakura Rain': u.sh('input tap %d %d' % u.centre(n)); time.sleep(1); u.tap('Sakura Rain'); time.sleep(1.5)
if playing(): sys.exit('it plays although nobody has pressed Play')
play = u.centre(u.find('Play'))                                    # (looked up before the recording starts: a look takes a second or two)

name = '/sdcard/tp-fgs.mp4'
t0 = time.time(); rec = subprocess.Popen([ADB, '-s', sys.argv[1], 'shell', f'screenrecord --time-limit 60 --bit-rate 8000000 {name}'], env={**os.environ, 'MSYS_NO_PATHCONV': '1'})
try:
    time.sleep(1); step(not playing(), 'at rest'); time.sleep(1)
    u.sh('input tap %d %d' % play); time.sleep(4); step(playing() and sounding() and service(), 'Play: it plays'); time.sleep(1)
    u.sh('input keyevent HOME'); time.sleep(6); step(sounding() and service(), 'Home: it plays on, as a foreground service')
    u.sh('cmd statusbar expand-notifications'); time.sleep(2.5); ns = u.nodes(); ours = next((x for x in ns if x['text'] == 'Third Planet'), None)
    if ours and not any(x['text'] == 'Stop' for x in ns):          # folded: the arrow nearest to its title
        more = [x for x in ns if x['desc'].startswith('Expand')]
        x, y = u.centre(ours)
        if more: u.sh('input tap %d %d' % u.centre(min(more, key=lambda n: abs(u.centre(n)[1] - y))))
        else: u.sh(f'input swipe {x} {y} {x} {y + 400} 300')       # (the arrow has another name in another language)
        time.sleep(1)
    step(ours is not None and sounding(), 'the notification is there, it still plays'); time.sleep(1.5)
    u.tap('Stop'); time.sleep(2); step(not sounding() and not service(), 'Stop: silence, the service has ended')
    u.sh('cmd statusbar collapse'); time.sleep(1); u.start(); time.sleep(2); step(not playing() and not service(), 'opened again: at rest'); time.sleep(1)
finally:
    u.sh('pkill -INT screenrecord'); rec.wait(20); time.sleep(1.5)
os.makedirs(os.path.join(ROOT, 'dist'), exist_ok=True); model = re.sub(r'\W+', '-', u.sh('getprop ro.product.model').strip())
out = os.path.join(ROOT, 'dist', f'fgs-{V}-{model}.mp4'); u.adb('pull', name, out); u.sh(f'rm -f {name}')
print(f'{os.path.relpath(out, ROOT)}, {os.path.getsize(out) // 1024} KB, no sound'); sys.exit(f'NOT GOOD: {bad}' if bad else 0)
