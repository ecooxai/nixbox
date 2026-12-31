#!/usr/bin/env python3
"""Taps the top bar fast, as fingers do, and asks after each burst whether the pointer is free again and the desktop still answers. Runs in the container of taps.sh.
usage: taps.py SECONDS SEED   WM=/aurora-wm; pictures go to /out"""
import ctypes, os, random, socket, struct, subprocess, sys, threading, time
SEC, SEED = float(sys.argv[1]), int(sys.argv[2]); random.seed(SEED); W, H, N = 1280, 800, 3; MSG = struct.Struct('<I5i q')
os.makedirs('/run/nixbox', exist_ok=True); srv = socket.socket(socket.AF_UNIX); srv.bind('/run/nixbox/display'); srv.listen(1); srv.settimeout(20)
log = open('/out/x-%d.log' % SEED, 'w'); run = lambda *a, **k: subprocess.Popen(a, stdout=log, stderr=log, **k)
X = run('/usr/lib/Xorg', ':0', '-config', 'nixbox.conf', '-modulepath', '/m,/usr/lib/xorg/modules', '-seat', 'nixbox', '-logfile', '/tmp/log', '-noreset', '-nolisten', 'tcp', '-ac'); app, _ = srv.accept()
fds = [os.memfd_create('b%d' % i) for i in range(N)]
for f in fds: os.ftruncate(f, W * H * 4)
socket.send_fds(app, [MSG.pack(1, W, H, W * 4, N, 60000, 0)], fds)
def frees():
    part = b''
    while d := app.recv(65536):
        part += d
        while len(part) >= 32:
            m, part = MSG.unpack(part[:32]), part[32:]
            if m[0] == 32: time.sleep(.004); app.sendall(MSG.pack(8, m[1], 0, 0, 0, 0, 0))
threading.Thread(target=frees, daemon=True).start()
os.environ.update(DISPLAY=':0', GDK_SCALE='1', HOME='/tmp/h', XDG_CONFIG_HOME='/tmp/h/.config', XDG_RUNTIME_DIR='/tmp/r'); os.makedirs('/tmp/h/.config'); os.makedirs('/tmp/r', 0o700)
x = ctypes.CDLL('libX11.so.6'); x.XOpenDisplay.restype = ctypes.c_void_p
for i in range(100):
    if d := x.XOpenDisplay(None): break
    time.sleep(.1)
d = ctypes.c_void_p(d); x.XDefaultRootWindow.restype = ctypes.c_ulong; root = x.XDefaultRootWindow(d)
time.sleep(1); wm = run(os.environ.get('WM', '/aurora-wm')); time.sleep(3)
apps = [run('xterm', '-T', 'app%d' % i, '-class', 'App%d' % i, '-geometry', '60x20+%d+%d' % (60 + i * 90, 90 + i * 40), '-e', 'cat') for i in range(5)]; time.sleep(2)
def touch(kind, p, finger=0): app.sendall(MSG.pack(2, kind, finger, *p, 0, 0))
def tap(p, hold, finger=0): touch(0, p, finger); time.sleep(hold); touch(2, p, finger)
def held():
    r = x.XGrabPointer(d, ctypes.c_ulong(root), 0, 4, 1, 1, ctypes.c_ulong(0), ctypes.c_ulong(0), ctypes.c_ulong(0)); x.XUngrabPointer(d, ctypes.c_ulong(0)); x.XSync(d, 0); return r
def mask():
    u = [ctypes.c_ulong() for _ in range(2)]; n = [ctypes.c_int() for _ in range(4)]; m = ctypes.c_uint(); x.XQueryPointer(d, ctypes.c_ulong(root), *map(ctypes.byref, u), *map(ctypes.byref, n), ctypes.byref(m)); return m.value
active = lambda: subprocess.run(['xprop', '-root', '_NET_ACTIVE_WINDOW'], capture_output=True, text=True).stdout.strip()
shot = lambda n: subprocess.run(['import', '-window', 'root', '/out/%s-%d.png' % (n, SEED)])
cpu = lambda: sum(map(int, open('/proc/%d/stat' % wm.pid).read().rsplit(')')[-1].split()[11:13])) / 100
shot('before'); xs = [int(v) for v in os.environ.get('XS', '').split(',') if v] or list(range(60, 700, 20)); taps = stuck = dead = 0; end = time.time() + SEC; c0, t0 = cpu(), time.time()
while time.time() < end:
    for _ in range(random.randint(4, 25)): tap((random.choice(xs), random.randint(3, 30)), random.choice((0, 0, .001, .005, .02, .06)), random.choice((0, 0, 0, 1))); taps += 1; time.sleep(random.choice((0, .002, .01, .03, .08)))
    time.sleep(.7)
    if held():
        stuck += 1; shot('stuck'); time.sleep(2)
        if held(): dead += 1; print(f'seed {SEED}: the pointer is still held 2.7 s after tap {taps}, buttons {mask():#x}', flush=True); break
c1, t1 = cpu(), time.time(); time.sleep(.5); shot('after')
# does it still answer? a tap on each of the windows' icons has to change the active window
seen = set(); icons = [int(v) for v in os.environ.get('ICONS', '').split(',') if v]; tap((74, 16), .05); time.sleep(.6)   # the first workspace, where the windows are
for p in icons: tap((p, 16), .05); time.sleep(.5); seen.add(active())
print(f'seed {SEED}: {taps} taps, held after 0.7 s: {stuck}, for good: {dead}, icons that work afterwards {len(seen)} of {len(icons)}, WM {100*(c1-c0)/(t1-t0):.0f}% of a core, alive {wm.poll() is None}', flush=True)
os._exit(bool(stuck or len(seen) < len(icons) or wm.poll() is not None))
