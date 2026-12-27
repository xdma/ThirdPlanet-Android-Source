#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""The app from outside, as a player and Android meet it: touches found by what the screen says, another process at its MIDI
port, sound taken away, the app left, killed, its files damaged. Technical checks only.
   tools/ui-test.py SERIAL [part ...]      parts: pages pads midi life files sessions about      (needs a debug build: tools/build.sh debug x86_64)
The app's data on the device is wiped."""
import os, re, subprocess, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ui import Ui, PKG

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
u = Ui(sys.argv[1]); parts = sys.argv[2:] or ['pages', 'pads', 'midi', 'life', 'files', 'sessions', 'about']; good = bad = 0
api = int(u.sh('getprop ro.build.version.sdk'))

def check(ok, what):
    global good, bad
    if ok: good += 1
    else: bad += 1
    if not ok or not what.startswith('.'): print(('PASS ' if ok else 'FAIL ') + what.lstrip('.'), flush=True)
    return ok
def fresh():
    u.sh(f'am force-stop {PKG}; pm clear {PKG}'); 
    if api >= 33: u.sh(f'pm grant {PKG} android.permission.POST_NOTIFICATIONS')
    u.adb('logcat', '-c'); u.start()
def on(name): n = u.find(name); return bool(n and n['on'])
def value(name):
    for n in u.nodes():
        if n['desc'].startswith(name + ', '): return n['desc'][len(name) + 2:]
def cell(name):
    for n in u.nodes():
        if n['desc'].startswith(name + ', '): return n
    raise RuntimeError(f'no {name}')
def until(f, sec=5):
    end = time.time() + sec
    while time.time() < end:
        if f(): return True
        time.sleep(0.2)
    return bool(f())
def scroll(name, exact=True):
    """Down the SYSTEM page until it says `name`; None if it never does."""
    w, h = map(int, re.findall(r'(\d+)x(\d+)', u.sh('wm size'))[-1]); u.sh(f'input swipe {w//2} {h//4} {w//2} {h*4//5} 80; input swipe {w//2} {h//4} {w//2} {h*4//5} 80'); time.sleep(0.6)
    for _ in range(12):
        n = u.find(name, exact, wait=0)
        if n and n['box'][3] - n['box'][1] > 20 and n['box'][3] < h * 0.92: return n
        u.sh(f'input swipe {w//2} {h*3//5} {w//2} {h*2//5} 250'); time.sleep(0.4)
def press(name, exact=True):
    n = scroll(name, exact)
    for _ in range(8):                                             # (the page may still be gliding: two looks have to agree)
        m = u.find(name, exact)
        if m and m['box'] == n['box']: break
        n = m or n
    u.sh('input tap %d %d' % u.centre(n)); time.sleep(0.5)
def files(cmd): return u.sh(f"run-as {PKG} sh -c '{cmd}'").strip()
def peer(*a, background=False):
    args = [os.environ.get('ADB') or __import__('ui').ADB, '-s', u.s, 'shell', 'CLASSPATH=/data/local/tmp/tp-peer.jar app_process / Peer ' + ' '.join(map(str, a)) + ' 2>&1']
    if background: return subprocess.Popen(args, stdout=subprocess.PIPE)
    return subprocess.run(args, capture_output=True, timeout=120).stdout.decode()
def says(o): return [l[5:].strip() for l in o.replace('\r', '').split('\n') if l.startswith('PEER ')]
def sounding():                                                    # Android's own list of who plays, by the app's uid
    uid = re.search(r'uid:(\d+)', u.sh(f'pm list packages -U {PKG}') )
    return 'state:started' in u.sh('dumpsys audio | grep "u/pid:%s/"' % uid[1])
def crashes():
    l = u.log(); c = [x for x in l.split('\n') if 'FATAL' in x or 'Fatal signal' in x or 'AndroidRuntime' in x]
    check(not c, f'no crash in the log {c[:3] if c else ""}')

PAGES = ['SKY', 'PLAY', 'LAYERS', 'DRONE', 'SEQ', 'LEAD', 'SEQ 2', 'PATTERN', 'ATMOS', 'SPACE', 'CHORDS', 'SYSTEM']

def pages():
    """Every page, every control on it: a drag moves a value, a double tap brings the piece's own back, a tap turns a switch over."""
    fresh(); check(u.find('Play') is not None, 'the app opens'); check(not on('Play'), 'and rests until it is asked to play')
    w, h = map(int, re.findall(r'(\d+)x(\d+)', u.sh('wm size'))[-1]); total = 0
    for p in PAGES[:-1]:
        u.page(p); ns = [n for n in u.nodes() if n['pkg'] == PKG]; vals = [n for n in ns if n['cls'] == 'SeekBar']; sw = [n for n in ns if n['cls'] == 'Switch' and not n['desc'] in ('HOLD', 'LOCK')]
        lost = [n['desc'] for n in ns if n['desc'] and (n['box'][2] <= n['box'][0] or n['box'][0] < 0 or n['box'][2] > w or n['box'][3] > h)]
        small = [(n['desc'], n['box'][2] - n['box'][0], n['box'][3] - n['box'][1]) for n in vals + sw if min(n['box'][2] - n['box'][0], n['box'][3] - n['box'][1]) < (24 * int(re.findall(r'\d+', u.sh('wm density'))[-1]) / 160) and not n['desc'].startswith('Accent')]
        check(not lost and not small, f'{p}: {len(vals)} values, {len(sw)} switches, all on the screen and large enough {lost[:3]} {small[:3]}'); total += len(vals) + len(sw)
        cmds = []; before = {}
        for n in vals:                                             # up if there is room above, else down
            name = n['desc'].rsplit(', ', 1)[0]; before[name] = n['desc']; x, y = u.centre(n); d = 200 if y > 0.2 * h else -200
            if name == 'Piece': continue                          # (another piece, other values everywhere: later)
            cmds.append(f'input swipe {x} {y} {x} {y - d} 120')
        for n in sw: before[n['desc']] = n['on']; x, y = u.centre(n); cmds.append(f'input tap {x} {y}')
        half = len(cmds) // 2 + 1; [u.sh(';'.join(cmds[i:i + half]), 120) for i in range(0, len(cmds), half)]; time.sleep(0.4)
        after = {(n['desc'].rsplit(', ', 1)[0] if n['cls'] == 'SeekBar' else n['desc']): (n['desc'] if n['cls'] == 'SeekBar' else n['on']) for n in u.nodes()}
        still = [k for k, v in before.items() if after.get(k) == v]
        # what stood at the end of its range is turned the other way; the pattern's steps and accents light one another
        still = [k for k in still if not k.startswith(('Step', 'Accent', 'Mute', 'Solo', 'Piece'))]
        for n in vals:
            name = n['desc'].rsplit(', ', 1)[0]
            if name in still: x, y = u.centre(n); d = -200 if y > 0.2 * h else 200; u.sh(f'input swipe {x} {y} {x} {max(5, y - d)} 120'); time.sleep(0.3); still = [k for k in still if k != name or value(name) == before[name].rsplit(', ', 1)[1]]
        if p == 'SKY': u.tap(before['Piece']); u.tap('Phaedra'); time.sleep(0.5); check(value('Piece') == 'Phaedra' and value('Mode') is not None, 'another piece from the list')
        if p == 'PLAY': still = [k for k in still if k != 'Play']; [u.tap(x) for x in ('Sync', 'Play') if on(x)]      # (Sync, touched after it, has put it to rest)
        check(not still, f'{p}: every control answers {still}')
    u.page('DRONE'); had = {n['desc'] for n in u.nodes() if n['cls'] == 'SeekBar'}; u.page('LAYERS'); u.tap('Shake Drone'); time.sleep(0.5); u.page('DRONE'); now = {n['desc'] for n in u.nodes() if n['cls'] == 'SeekBar'}; check(len(now - had) >= 3, f'Shake Drone turns {len(now - had)} of its values')
    a = on('HOLD'), on('LOCK'); u.tap('HOLD'); u.tap('LOCK'); time.sleep(0.4); check((on('HOLD'), on('LOCK')) == (not a[0], not a[1]), 'HOLD and LOCK on the bar'); u.tap('HOLD'); u.tap('LOCK')
    check(total > 150, f'{total} controls touched')
    u.page('SPACE'); c = cell('Reverb'); x, y = u.centre(c); u.sh(f'input tap {x} {y}; input tap {x} {y}'); time.sleep(0.5); own = value('Reverb'); u.sh(f'input swipe {x} {y} {x} {y + 120} 150'); time.sleep(0.3); moved = value('Reverb'); u.sh(f'input tap {x} {y}; input tap {x} {y}'); time.sleep(0.5); check(moved != own and value('Reverb') == own and u.find('Close', wait=0.2) is None, f'a double tap brings the piece\'s own value back: {own}, {moved}, {value("Reverb")}')
    u.tap('Reverb, ' + value('Reverb')); check(u.find('More', wait=2) is not None, 'a tap opens the exact setting'); a = value('Reverb'); u.tap('More'); u.tap('More'); u.tap('Close'); time.sleep(0.3); check(int(value('Reverb')) == int(a) + 2, f'and + moves it by one: {a} to {value("Reverb")}')
    u.tap('Echo time, ' + value('Echo time')); u.tap('1/2'); time.sleep(0.4); check(value('Echo time') == '1/2', 'a choice is taken from its list')
    u.tap('Echo time, 1/2'); u.find('Close'); u.sh('input keyevent BACK'); time.sleep(0.4); check(u.find('Close', wait=0.3) is None and u.find('SKY page', wait=1) is not None, 'Back closes the list, not the app')
    pid = u.alive()
    for r in (1, 0):
        u.sh(f'settings put system accelerometer_rotation 0; settings put system user_rotation {r}'); time.sleep(1.5)
        n = u.find('SKY page'); check(n is not None and value('Echo time') == '1/2' and u.alive() == pid, f'turned to {"landscape" if r else "portrait"}: the same page, the same values')
    crashes()

def pads():
    """The three banks by touch, latch, and the same pads over MIDI."""
    fresh(); u.tap('Play'); time.sleep(1); u.tap('FX'); time.sleep(0.4); c = u.find('Shimmer'); check(c is not None, 'the effects have their names')
    names = [n['desc'] for n in u.nodes() if n['cls'] == 'Button']; check(all(x in names for x in ('Repeat', 'Time', 'Tape stop', 'Freeze', 'Wash', 'Supernova')), 'sixteen effects')
    u.tap('LATCH'); u.tap('Shimmer'); time.sleep(0.3); check(on('Shimmer'), 'latched: held without a finger'); u.tap('MOVES'); u.tap('Rise'); time.sleep(0.3); check(on('Rise'), 'a move held with it'); u.tap('FX'); check(on('Shimmer'), 'still held after a look at another bank')
    u.tap('LATCH'); time.sleep(0.3); u.tap('LATCH'); check(not on('Shimmer'), 'latch off lets go'); u.tap('LATCH'); u.tap('LEAD')
    a, b = u.centre(u.find('Lead 1, D')), u.centre(u.find('Lead 4, G')); u.sh(f'input swipe {a[0]} {a[1]} {b[0]} {b[1]} 900'); check(u.alive() != '', 'a slide over the Lead')
    three = lambda: sum(n['on'] for n in u.nodes() if n['desc'] in ('Shimmer', 'Wash', 'Freeze')); u.tap('FX'); time.sleep(0.3); xy = [c for k in ('Shimmer', 'Wash', 'Freeze') for c in u.centre(u.find(k))]; q = peer('fingers', 6000, *xy, background=True); held = until(lambda: three() == 3, 5); q.communicate(); check(held, 'three fingers hold three effects'); check(until(lambda: three() == 0, 3), 'and let go of all three')
    q = peer('fingers', 6000, *xy, background=True); until(lambda: on('Wash'), 5); u.sh('input keyevent HOME'); q.communicate(); u.start(); check(three() == 0, 'the app left with fingers down: nothing hangs')
    crashes()

def midi():
    """Another process at the app's MIDI port: it leads, it listens, it plays."""
    fresh(); u.page('PLAY'); 
    for q in ('Seq out', 'Seq 2 out'): u.tap(q + ', Sound'); u.tap('Both'); time.sleep(0.3)
    u.tap('Sync'); time.sleep(0.4); check(on('Sync') and not on('Play'), 'Sync on: it rests and waits'); check(u.find('External clock, WAITING', exact=False) is not None, 'the bar on top says so')
    for bpm in (133, 84):
        q = peer('lead', bpm, 6, background=True); time.sleep(6.5); m = u.find('External clock, EXT', exact=False, wait=1); got = q.communicate()[0].decode(); [check(l.startswith('ok'), 'MIDI in: ' + l) for l in says(got) if l != 'done']
        check(m is not None and abs(float(m['desc'].split(', ')[-1]) - bpm) < 1.5, f'shows the leader\'s tempo: {m and m["desc"]}'); check(until(lambda: not on('Play')), 'Stop rests it')
    u.tap('Sync'); time.sleep(0.5); check(on('Play'), 'Sync off: it plays on its own tempo'); u.tap('Play'); time.sleep(0.5)
    u.page('SYSTEM'); 
    y = u.centre(scroll('Send MIDI clock'))[1]; b = min((x for x in u.nodes() if x['desc'] in ('On', 'Off')), key=lambda x: abs(u.centre(x)[1] - y)); u.sh('input tap %d %d' % u.centre(b)); time.sleep(0.3)
    at = u.centre(u.find('Play')); q = peer('listen', 96, 11, background=True); time.sleep(2.5); u.sh('input tap %d %d; sleep 5; input tap %d %d' % (at + at)); got = q.communicate()[0].decode(); [check(l.startswith('ok'), 'MIDI out: ' + l) for l in says(got) if l not in ('done', 'listens')]
    u.page('LAYERS'); peer('play', 55); check(u.alive() != '', 'a note comes in'); crashes()

def foreground(): return 'isForeground=true' in u.sh(f'dumpsys activity services {PKG}')
def stop(sec=6):
    """Stop, by the notification's own button."""
    u.sh('cmd statusbar expand-notifications'); time.sleep(1.2)
    ns = u.nodes(); ours = next((n for n in ns if n['text'] == 'Third Planet'), None)
    if ours and not any(n['text'] == 'Stop' for n in ns):          # folded: the arrow nearest to its title
        more = [n for n in ns if n['desc'].startswith('Expand')]
        if more: u.sh('input tap %d %d' % u.centre(min(more, key=lambda n: abs(u.centre(n)[1] - u.centre(ours)[1])))); time.sleep(0.8)
    u.tap('Stop'); u.sh('cmd statusbar collapse'); return until(lambda: not foreground(), sec)

def life():
    """What Android does to an app: another app's sound, the background, the notification, the end of the process."""
    fresh(); u.tap('Play'); time.sleep(1); check(until(sounding), 'it sounds')
    q = peer('focus', 'call', 4, background=True); check(until(lambda: u.find('Another app has the sound', exact=False, wait=0) is not None, 4), 'a call takes the sound: the screen says so'); check(on('Play'), 'the piece stands still, it is not stopped'); q.communicate(); check(until(lambda: u.find('Another app has the sound', exact=False, wait=0) is None, 4) and on('Play'), 'and goes on after the call')
    o = says(peer('focus', 'music', 3)); check(any(l.startswith('ok') for l in o), f'another player starts and is left alone: {o[1:2]}'); check(until(lambda: not on('Play'), 3), 'another player takes the sound for good: the piece rests'); u.tap('Play'); time.sleep(0.6); check(on('Play'), 'and plays again when asked')
    u.sh('input keyevent HOME'); time.sleep(2.5); s = u.sh(f'dumpsys activity services {PKG}'); check('PlaybackService' in s and 'isForeground=true' in s and until(sounding), 'in the background it plays on, as a foreground service'); n = u.sh('dumpsys notification --noredact'); check('Third Planet' in n, 'with a notification')
    stopped = stop()
    check(stopped, 'Stop in the notification ends it'); time.sleep(1); u.start(); check(not on('Play'), 'back on the screen it rests')
    u.tap('Play'); time.sleep(0.6); u.sh('input keyevent HOME'); time.sleep(1.5); peer('focus', 'call', 4); check(until(sounding, 4) and foreground(), 'a call while it plays in the background: it goes on afterwards'); time.sleep(1.5); check(stop() and until(lambda: not sounding(), 3), 'and Stop still ends sound and service'); u.start(); check(not on('Play'), 'at rest after it')
    u.tap('Play'); time.sleep(0.6); u.sh('input keyevent HOME'); time.sleep(1.5); q = peer('focus', 'call', 14, background=True); time.sleep(2.5); check(stop(), 'Stop during a call ends it'); q.communicate(); time.sleep(1.5); check(not sounding() and not foreground(), 'and the end of the call does not bring it back'); u.start(); check(not on('Play'), 'at rest after that too')
    if 'uid=0' in u.sh('id'):                                      # (only the system may say this: an emulator with `adb root`)
        for where in ('on the screen', 'in the background'):
            u.tap('Play'); time.sleep(1); 
            if where != 'on the screen': u.sh('input keyevent HOME'); time.sleep(1.5)
            u.sh('am broadcast -a android.media.AUDIO_BECOMING_NOISY'); time.sleep(1.5); check(where == 'on the screen' or until(lambda: not foreground() and not sounding(), 4), f'headphones out {where}: the piece rests'); u.start(); check(not on('Play'), 'and does not go on by itself')
    u.page('PLAY'); u.tap('Sync'); u.sh('input keyevent HOME'); time.sleep(1.5); check(foreground(), 'waiting for a clock in the background'); check(stop(), 'Stop ends the waiting'); u.start(); u.page('PLAY'); check(on('Sync') and not on('Play'), 'Sync stays as it was set'); u.tap('Sync'); time.sleep(0.5); u.tap('Play')
    u.page('DRONE'); a = value('Phaser'); c = cell('Phaser'); x, y = u.centre(c); u.sh(f'input swipe {x} {y} {x} {y + 160} 150'); u.tap('Drone voice, Organ'); u.tap('Glass'); time.sleep(2.6); v = value('Phaser'); check(v != a, f'a value is changed: {a} to {v}')
    pid = u.alive(); files(f'kill -9 {pid}'); time.sleep(1); check(u.alive() != pid, 'the process is killed without a warning'); u.start(); check(value('Phaser') == v and value('Drone voice') == 'Glass', f'all as it was: page, Phaser {value("Phaser")}, voice {value("Drone voice")}')
    size = files('wc -c < files/state/auto.tpa'); worst = []
    for wait in (0.25, 0.5, 0.8, 1.2, 1.8, 2.6):                    # killed ever so soon after a start: the state is the same, on the disk and after the next start
        files(f'kill -9 {u.alive()}; rm -f files/state/starting'); time.sleep(0.4); u.sh(f'am start -n {PKG}/.MainActivity; sleep {wait}'); files(f'kill -9 {u.alive()}; rm -f files/state/starting'); time.sleep(0.3); n = files('wc -c < files/state/auto.tpa'); worst.append(int(n or 0))
    u.start(); check(min(worst) > 1000 and value('Phaser') == v and value('Drone voice') == 'Glass', f'killed right after its start, six times: all as it was ({size} bytes, then {worst}), Phaser {value("Phaser")}')
    u.tap('Play'); u.page('SYSTEM'); time.sleep(0.5); u.sh('input keyevent HOME'); time.sleep(1); pid = u.alive(); u.sh('cmd statusbar expand-notifications; sleep 1; cmd statusbar collapse'); u.start(); check(u.alive() == pid and on('Play'), 'away and back while it plays')
    u.tap('Play'); crashes()

def files_():
    """Its files: sessions, damage, starts that fail."""
    fresh(); u.page('LEAD'); u.tap('Lead voice, Odyssey'); u.tap('Flute'); time.sleep(2.5); ls = files('ls files/state'); check('auto.tpa' in ls, f'saved by itself: {ls.split()}')
    c = cell('Glide'); x, y = u.centre(c); u.sh(f'input swipe {x} {y} {x} {y - 160} 150'); time.sleep(2.5); check('auto.tpa.bak' in files('ls files/state'), 'the one before is kept')
    u.sh(f'am force-stop {PKG}'); files('dd if=/dev/zero of=files/state/auto.tpa bs=1 seek=200 count=40 conv=notrunc'); u.start(); u.page('LEAD'); check(value('Lead voice') == 'Flute', f'the state damaged: the copy before it is taken, Lead voice {value("Lead voice")}')
    u.sh(f'am force-stop {PKG}'); files('echo x > files/state/auto.tpa; echo y > files/state/auto.tpa.bak'); u.start(); u.page('LEAD'); check(value('Lead voice') == 'Odyssey', 'both damaged: the pieces as they came, and the app runs')
    u.tap('Lead voice, Odyssey'); u.tap('Theremin'); time.sleep(2.5); u.sh(f'am force-stop {PKG}'); files('echo 2 > files/state/starting'); u.start(); u.page('LEAD'); check(value('Lead voice') == 'Odyssey', 'two starts that failed: the pieces start afresh'); u.page('SYSTEM'); a = scroll('Open Put aside', False); check(a is not None, 'the state is among the sessions: ' + files('ls files/sessions').replace('\n', ', '))
    name = sorted(x for x in files('ls files/sessions').split('\n') if 'before' not in x)[-1].strip()[:-4]; press('Open ' + name); u.tap('Open' if u.find('Open', wait=0.5) else 'OPEN'); time.sleep(0.8); u.page('LEAD'); check(value('Lead voice') == 'Theremin', f'and can be opened: Lead voice {value("Lead voice")}')
    time.sleep(8); check('starting' not in files('ls files/state').split(), 'a start that holds clears the count')
    crashes()

def sessions():
    """Sessions with a name, Android's file picker out and in, a file that is none, the chords out, the licences."""
    fresh(); u.sh('rm -f /sdcard/Download/*.tpa /sdcard/Download/*.progression /sdcard/Download/other.bin; echo nothing > /sdcard/Download/other.bin'); u.page('LEAD'); u.tap('Lead voice, Odyssey'); u.tap('Flute'); time.sleep(0.3)
    u.page('SYSTEM'); press('Save as', False); check(u.find('Save the session as') is not None, 'Save as asks for a name'); u.sh('input keyevent MOVE_END; input text "%sTest"'); u.tap('Save' if u.find('Save', wait=0.5) else 'SAVE'); time.sleep(0.5)
    ls = files('ls files/sessions'); check('Timewind Test.tpa' in ls, f'saved: {ls}'); check(scroll('Open Timewind Test') is not None, 'and listed')
    u.page('LEAD'); u.tap('Lead voice, Flute'); u.tap('Theremin'); time.sleep(0.3); u.page('SYSTEM'); press('Open Timewind Test'); u.tap('Open' if u.find('Open', wait=0.5) else 'OPEN'); time.sleep(0.8); u.page('LEAD'); check(value('Lead voice') == 'Flute', f'opened: Lead voice {value("Lead voice")}')
    def picker(done):                                              # Android's own screen, whatever its version calls the button
        ok = until(lambda: PKG not in {n['pkg'] for n in u.nodes()}, 6); done(); return until(lambda: PKG in {n['pkg'] for n in u.nodes()}, 8) and ok
    def save(): u.tap('Save' if u.find('Save', wait=2) else 'SAVE')
    u.page('SYSTEM'); press('Export Timewind Test'); check(picker(save), 'Export opens the phone\'s file picker'); ls = u.sh('ls -la /sdcard/Download'); check('Timewind Test.tpa' in ls, 'the session is in Downloads')
    a, b = files('md5sum "files/sessions/Timewind Test.tpa"').split()[0], u.sh('md5sum "/sdcard/Download/Timewind Test.tpa"').split()[0]; check(a == b, 'the same file, byte for byte')
    press('Delete Timewind Test'); u.tap('Delete' if u.find('Delete', wait=0.5) else 'DELETE'); time.sleep(0.5); check('Timewind' not in files('ls files/sessions'), 'deleted here')
    u.page('LEAD'); u.tap('Lead voice, Flute'); u.tap('Theremin'); time.sleep(0.3)
    def choose(name):
        def f():
            if not u.find(name, wait=2):
                for m in ('Show roots', 'Downloads'):
                    n = u.find(m, wait=1)
                    if n: u.sh('input tap %d %d' % u.centre(n)); time.sleep(1)
            u.tap(name)
        return f
    u.page('SYSTEM'); press('Import', False); check(picker(choose('other.bin')), 'Import opens it too'); time.sleep(0.8); u.page('LEAD'); check(value('Lead voice') == 'Theremin', 'a file that is no session changes nothing')
    u.page('SYSTEM'); press('Import', False); picker(choose('Timewind Test.tpa')); time.sleep(0.8); u.page('LEAD'); check(value('Lead voice') == 'Flute', f'the session comes back: Lead voice {value("Lead voice")}')
    u.page('CHORDS'); u.tap('Export chords'); check(picker(save), 'Export chords opens it'); g = u.sh('cat /sdcard/Download/*.progression'); check('"chords"' in g or 'chord' in g.lower(), f'an MPC progression: {g[:90]!r}')
    u.page('SYSTEM'); press('Start afresh', False); u.tap('Start afresh' if u.find('Start afresh', wait=0.5) else 'START AFRESH'); time.sleep(0.8); u.page('LEAD'); check(value('Lead voice') == 'Odyssey', 'afresh: the pieces as they came')
    u.page('SYSTEM'); press('Licences and authors'); check(u.find('1 Authors and notices') is not None and u.find('3 GNU GPL version 3') is not None, 'the licences are listed'); u.tap('3 GNU GPL version 3'); check(u.find('GNU GENERAL PUBLIC LICENSE', False) is not None, 'and can be read')
    u.sh('input keyevent BACK; sleep 1; input keyevent BACK; rm -f /sdcard/Download/*.tpa /sdcard/Download/*.progression /sdcard/Download/other.bin'); crashes()

def about():
    """What the app says about its source and about privacy, and the way there."""
    fresh(); v = re.search(r'versionName=(\S+)', u.sh(f'dumpsys package {PKG}'))[1]; page = f'https://github.com/xdma/ThirdPlanet-Android-Source/releases/tag/v{v}'
    u.page('SYSTEM'); check(scroll(page.removeprefix('https://'), exact=False) is not None, 'About names the page with the source of this version')
    time.sleep(1); press('Privacy'); check(u.find('collects nothing', exact=False) is not None, 'the privacy policy opens inside the app'); u.sh('input keyevent BACK'); time.sleep(1)
    press('Source code'); check(until(lambda: page in u.sh('dumpsys activity activities')), 'Source code opens that page'); u.start(); crashes()

if {'midi', 'life', 'pads'} & set(parts):
    jar = os.path.join(ROOT, 'build', 'peer', 'peer.jar'); u.adb('push', jar.replace('\\', '/'), '/data/local/tmp/tp-peer.jar')
    if not os.path.exists(jar): sys.exit('no build/peer/peer.jar: run tools/peer.sh first')
for p in parts:
    print('--', p, flush=True)
    try: {'pages': pages, 'pads': pads, 'midi': midi, 'life': life, 'files': files_, 'sessions': sessions, 'about': about}[p]()
    except Exception as e: check(False, f'{p}: {type(e).__name__}: {e}')
print(f'{good} passed, {bad} failed'); sys.exit(1 if bad else 0)
