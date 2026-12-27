#!/usr/bin/env python3
"""Drives the app on a device by what its screen says (uiautomator), for tools/ui-test.py and for a look by hand.
   tools/ui.py SERIAL tap "Play" | shot FILE | list | page SKY"""
import os, re, shutil, subprocess, sys, time, xml.etree.ElementTree as ET

ADB = os.environ.get('ADB') or next((p for p in map(os.path.expanduser, ('~/AppData/Local/Android/Sdk/platform-tools/adb.exe', '~/Library/Android/sdk/platform-tools/adb', '~/Android/Sdk/platform-tools/adb')) if os.path.exists(p)), None) or shutil.which('adb') or 'adb'
PKG = 'app.thirdplanet'

class Ui:
    def __init__(self, serial): self.s = serial
    def adb(self, *a, text=True, timeout=60):
        r = subprocess.run([ADB, '-s', self.s, *a], capture_output=True, timeout=timeout, env={**os.environ, 'MSYS_NO_PATHCONV': '1'})
        return r.stdout.decode('utf-8', 'replace') if text else r.stdout
    def sh(self, cmd, timeout=60): return self.adb('shell', cmd, timeout=timeout)
    def nodes(self):
        for _ in range(4):
            x = self.adb('exec-out', 'uiautomator dump --compressed /data/local/tmp/ui.xml >/dev/null; cat /data/local/tmp/ui.xml')
            try: root = ET.fromstring(x[x.index('<?xml'):])
            except (ValueError, ET.ParseError): time.sleep(0.4); continue
            out = []
            for n in root.iter('node'):
                b = [int(v) for v in re.findall(r'-?\d+', n.get('bounds'))]
                out.append(dict(desc=n.get('content-desc'), text=n.get('text'), cls=n.get('class').split('.')[-1], on=n.get('checked') == 'true', box=b, pkg=n.get('package')))
            return out
        raise RuntimeError('no screen from uiautomator')
    def find(self, name, exact=True, wait=3.0):
        end = time.time() + wait; looks = 0
        while True:
            looks += 1
            for n in self.nodes():
                for t in (n['desc'], n['text']):
                    if t and (t == name if exact else name in t): return n
            if time.time() > end and (looks > 2 or not wait): return None       # (on a slow emulator one look takes seconds)
    def centre(self, n): return (n['box'][0] + n['box'][2]) // 2, (n['box'][1] + n['box'][3]) // 2
    def tap(self, name, exact=True):
        n = self.find(name, exact)
        if not n: raise RuntimeError(f'nothing on the screen says "{name}"')
        x, y = self.centre(n); self.sh(f'input tap {x} {y}'); return n
    def page(self, name): self.tap(name + ' page'); time.sleep(0.4)
    def shot(self, path): open(path, 'wb').write(self.adb('exec-out', 'screencap', '-p', text=False))
    def alive(self): return self.sh(f'pidof {PKG}').strip()
    def start(self): self.sh(f'am start -W -n {PKG}/.MainActivity'); time.sleep(1.5)
    def log(self): return self.adb('logcat', '-d', '-s', 'thirdplanet:V', 'AndroidRuntime:E', 'DEBUG:F', 'libc:F')

if __name__ == '__main__':
    u = Ui(sys.argv[1]); a = sys.argv[2:]
    if a[0] == 'tap': u.tap(a[1])
    elif a[0] == 'shot': u.shot(a[1])
    elif a[0] == 'page': u.page(a[1])
    elif a[0] == 'list':
        for n in u.nodes():
            if n['desc'] or n['text']: print(n['cls'], repr(n['desc'] or n['text']), 'on' if n['on'] else '', n['box'])
