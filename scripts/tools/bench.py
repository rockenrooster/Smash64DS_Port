"""Tick-HUD rows for gate-ROM matches, with one debugger stop per 32 presented frames.

  python scripts/tools/bench.py BUILD TAG RUNS [--frames N] [--set NAME=VALUE]...
         [--extra NAME]... [--shots F1,F2,...] [--jobs 2] [--out DIR] [--compare BASETAG]

BUILD   a gate ROM directory (build_gate_rom.ps1): a name under builds/, or a path.
RUNS    comma list of ROSTER:STAGE, e.g. "cast:7,duo:6,mixA:5". A roster is a name
        from ROSTERS below, or "k0.k1.k2.k3/c0.c1.c2.c3" (fighter kind and P4
        content per slot, kind 255 = the preset's). A "duo" roster is a one-on-one
        match (slots 2 and 3 empty): the source draws it in high detail.
--set   words written at main(), before the match is configured.
--extra words printed at the end of each run.
--shots pictures of both screens as they show presented frame F, native size (256x384),
        <out>/shots/<TAG>-<roster>-g<stage>/fNNNN.png; --compare then counts the pixels
        that differ from BASETAG's and writes a side-by-side for each that does.
--jobs  runs side by side. Whatever is asked, at most EMULATORS emulators run on this
        PC at once, every tree counted (the owner's limit; ask before raising it).

One CSV a run, <out>/<TAG>-<roster>-g<stage>.csv: the same columns as
sample-tick-hud-buckets.ps1, frames 2 up to N+1. DGSA/DGSB are the replay digest of
the frame's two logic ticks, so two builds whose rows carry equal digests played the
same match. --compare prints the paired difference against BASETAG's CSVs.

It replaces nothing in worst_case_sweep.ps1 (the acceptance run); it is the quick
A/B for a change that keeps the digest: about a minute a match instead of ten.
"""
import argparse
import contextlib
import csv
import ctypes
import ctypes.wintypes as wt
import msvcrt
import os
import re
import shutil
import statistics
import struct
import subprocess
import sys
import threading
import time

LAB = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))).replace('\\', '/')
TARGET = 'smash64ds-p2-fourcpu-tickhud-hwtri'
GDB = 'C:/devkitPro/devkitARM/bin/arm-none-eabi-gdb.exe'
# The runner slot whose emulator, SD image and settings the private copies are
# made from: the main checkout owns the emulators.
MAIN = 'D:/Stuff/DevFolder/Recomps_DS/Smash64DS_Port'
SLOT = MAIN + '/emulators/melonds-runners/slot1/'

BUCKETS = ['ALL', 'FTR', 'STG', 'BG', 'AUD', 'HUD', 'SRC', 'MISC', 'OTHR', 'WAIT', 'WORK',
           'SHDT', 'SWRM', 'GCRA', 'SCPU', 'SCAT', 'SPRM', 'SINT', 'SPHD', 'SPHC', 'MWPN',
           'MITM', 'MEFX', 'MACT', 'MPRT', 'MTEX', 'MCAP', 'MPRO', 'MCAM', 'MFLS', 'GPOL',
           'GVTX', 'DGSA', 'DGSB', 'STRD']
NONE = [0, 0, 0, 0]
PRESET = [255] * 4
# name: (kinds, contents, two_fighters)
ROSTERS = {
    'cast': (PRESET, NONE, 0),                          # Samus, Fox, Captain Falcon, DK
    'heavy': ([0, 1, 0, 1], [9, 13, 17, 20], 0),        # Crash, Sonic, MrGAW, Palutena
    'heavyike': ([0, 1, 0, 7], [9, 13, 17, 19], 0),     # the same without Palutena's files
    'mixA': ([6, 0, 7, 7], [4, 9, 19, 14], 0),
    'mixB': ([1, 0, 10, 1], [13, 10, 16, 3], 0),
    'mixC': ([7, 1, 7, 8], [2, 8, 18, 0], 0),
    'mixD': ([7, 7, 7, 0], [5, 6, 11, 17], 0),
    'duo': ([0, 1, 255, 255], NONE, 1),                 # Mario, Fox
    'duoSC': ([3, 7, 255, 255], NONE, 1),               # Samus, Captain Falcon
    'duoDL': ([2, 5, 255, 255], NONE, 1),               # DK, Link
    'duoYK': ([6, 8, 255, 255], NONE, 1),               # Yoshi, Kirby
    'duoPN': ([9, 11, 255, 255], NONE, 1),              # Pikachu, Ness
    'duoCS': ([0, 1, 255, 255], [9, 13, 0, 0], 1),      # Crash, Sonic
    'duoGI': ([0, 7, 255, 255], [17, 19, 0, 0], 1),     # MrGAW, Ike
}
EMULATORS = 2
HIDE = subprocess.STARTUPINFO()
HIDE.dwFlags |= subprocess.STARTF_USESHOWWINDOW
HIDE.wShowWindow = 0


def word(v):
    return sum((x & 255) << (8 * i) for i, x in enumerate(v))


def roster(name):
    if name in ROSTERS:
        return ROSTERS[name]
    kinds, contents = name.split('/')
    k = [int(x) for x in kinds.split('.')]
    c = [int(x) for x in contents.split('.')]
    return (k + [255] * 4)[:4], (c + [0] * 4)[:4], 1 if len(k) == 2 else 0


def build_dir(name):
    for d in (name, f'{LAB}/builds/{name}', f'{MAIN}/builds/{name}'):
        if os.path.exists(f'{d}/{TARGET}.nds'):
            return d.replace('\\', '/')
    sys.exit(f'no {TARGET}.nds in {name}')


def emulator(place, port, exe=SLOT + 'melonDS.exe', kind=''):
    """The place's private melonDS folder: its own exe (it reads the settings beside
    itself), settings, ports and SD image. Another build of the emulator is another
    `kind` of folder."""
    d = f'{MAIN}/builds/emulator-slots/{place}{kind}/'
    os.makedirs(d + 'storage/saves', exist_ok=True)
    os.makedirs(d + 'storage/states', exist_ok=True)
    if not os.path.exists(d + 'melonDS.exe') or os.path.getmtime(d + 'melonDS.exe') < os.path.getmtime(exe):
        shutil.copy2(exe, d + 'melonDS.exe')
    for f in ('dldi.bin', 'dldi.bin.idx'):
        if not os.path.exists(d + 'storage/' + f):
            shutil.copy2(SLOT + 'storage/' + f, d + 'storage/')
    t = open(SLOT + 'melonDS.toml', encoding='utf-8').read()
    t = t.replace(SLOT[:-1] + '/storage', d + 'storage')
    t = re.sub(r'\b3343\b', str(port), t)
    t = re.sub(r'\b3344\b', str(port + 1), t)
    t = re.sub(r'(?m)^GdbEnabled = \w+', 'GdbEnabled = true', t)
    t = re.sub(r'(?m)^GdbARM9BreakOnStartup = \w+', 'GdbARM9BreakOnStartup = true', t)
    t = re.sub(r'(?ms)(\[(?:Instance0\.)?Gdb\.ARM9\][^\[]*?BreakOnStartup = )\w+', r'\1true', t)
    if 'slot1/storage' in t:
        raise RuntimeError('the private settings still name the runner slot')
    with open(d + 'melonDS.toml', 'w', encoding='utf-8') as f:
        f.write(t)
    return d


@contextlib.contextmanager
def emulator_slot():
    """One of the PC's EMULATORS places, held while the block runs. The locks are
    files under the main checkout, so every tree's runs share them; Windows drops
    a lock when its process ends, however it ends."""
    folder = f'{MAIN}/builds/emulator-slots'
    os.makedirs(folder, exist_ok=True)
    while True:
        for i in range(EMULATORS):
            f = open(f'{folder}/{i}.lock', 'a+')
            try:
                f.seek(0)
                msvcrt.locking(f.fileno(), msvcrt.LK_NBLCK, 1)
            except OSError:
                f.close()
                continue
            try:
                yield i
            finally:
                f.seek(0)
                msvcrt.locking(f.fileno(), msvcrt.LK_UNLCK, 1)
                f.close()
            return
        time.sleep(1.0)


def window_of(pid):
    """The process's melonDS window."""
    found = []
    user32 = ctypes.windll.user32
    proc = ctypes.WINFUNCTYPE(ctypes.c_bool, wt.HWND, wt.LPARAM)

    def each(hwnd, _):
        owner = wt.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(owner))
        title = ctypes.create_unicode_buffer(200)
        user32.GetWindowTextW(hwnd, title, 200)
        if owner.value == pid and 'melonDS' in title.value:
            found.append(hwnd)
        return True
    user32.EnumWindows(proc(each), 0)
    return found[0] if found else None


def picture(pid):
    """Both screens, 256x384, of a stopped emulator. Its window sits past the
    desktop's edge and never takes focus; each screen is stretched to 512x384 there,
    so every second pixel is the DS's own."""
    from PIL import Image
    user32, gdi32 = ctypes.windll.user32, ctypes.windll.gdi32
    user32.PrintWindow.argtypes = [wt.HWND, wt.HDC, wt.UINT]
    user32.GetWindowDC.restype = gdi32.CreateCompatibleDC.restype = wt.HDC
    user32.GetWindowDC.argtypes = [wt.HWND]
    gdi32.CreateCompatibleDC.argtypes = [wt.HDC]
    gdi32.CreateCompatibleBitmap.argtypes = [wt.HDC, ctypes.c_int, ctypes.c_int]
    gdi32.CreateCompatibleBitmap.restype = wt.HBITMAP
    gdi32.SelectObject.argtypes = [wt.HDC, wt.HGDIOBJ]
    gdi32.GetDIBits.argtypes = [wt.HDC, wt.HBITMAP, wt.UINT, wt.UINT, ctypes.c_void_p, ctypes.c_void_p, wt.UINT]
    gdi32.DeleteObject.argtypes = [wt.HGDIOBJ]
    gdi32.DeleteDC.argtypes = [wt.HDC]
    user32.ReleaseDC.argtypes = [wt.HWND, wt.HDC]
    hwnd = window_of(pid)
    if not hwnd:
        return None
    x = user32.GetSystemMetrics(76) + user32.GetSystemMetrics(78) + 200   # past the virtual screen
    user32.ShowWindow(hwnd, 4)                                             # SW_SHOWNOACTIVATE
    w, h = 0, 0
    for _ in range(6):
        outer, client = wt.RECT(), wt.RECT()
        user32.GetWindowRect(hwnd, ctypes.byref(outer))
        user32.GetClientRect(hwnd, ctypes.byref(client))
        frame_w, frame_h = outer.right - outer.left - client.right, outer.bottom - outer.top - client.bottom
        want = (512 + frame_w, 768 + MENU_BAR + frame_h)
        user32.SetWindowPos(hwnd, None, x, 0, want[0], want[1], 0x14)      # NOACTIVATE | NOZORDER
        time.sleep(0.15)
        user32.GetWindowRect(hwnd, ctypes.byref(outer))
        w, h = outer.right - outer.left, outer.bottom - outer.top
        if (w, h) == want:
            break
    dc = user32.GetWindowDC(hwnd)
    mem = gdi32.CreateCompatibleDC(dc)
    bmp = gdi32.CreateCompatibleBitmap(dc, w, h)
    old = gdi32.SelectObject(mem, bmp)
    user32.PrintWindow(hwnd, mem, 2)                                       # PW_RENDERFULLCONTENT
    header = struct.pack('<IiiHHIIiiII', 40, w, -h, 1, 32, 0, 0, 0, 0, 0, 0)
    pixels = ctypes.create_string_buffer(w * h * 4)
    gdi32.GetDIBits(mem, bmp, 0, h, pixels, ctypes.create_string_buffer(header, 44), 0)
    gdi32.SelectObject(mem, old)
    gdi32.DeleteObject(bmp)
    gdi32.DeleteDC(mem)
    user32.ReleaseDC(hwnd, dc)
    image = Image.frombuffer('RGB', (w, h), pixels, 'raw', 'BGRX', 0, 1)
    origin = wt.POINT(0, 0)
    user32.ClientToScreen(hwnd, ctypes.byref(origin))
    left, top = origin.x - outer.left, origin.y - outer.top + MENU_BAR
    return image.crop((left, top, left + 512, top + 768)).resize((256, 384), Image.NEAREST)


# melonDS's menu bar: at 21 both screens land on whole 2x2 blocks.
MENU_BAR = 21


def listening(port):
    n = subprocess.run(['netstat', '-an', '-p', 'tcp'], capture_output=True, text=True, startupinfo=HIDE).stdout
    return re.search(rf':{port}\s+\S+\s+LISTENING', n) is not None


def run_name(args, run):
    return f'{args.tag}-{run[0].replace("/", "_")}-g{run[1]}'


def shot_dir(args, run):
    return f'{args.out}/shots/{run_name(args, run)}'


def script(d, port, pid, run, args):
    kinds, contents, two = roster(run[0])
    sets = [f'gNdsLabFourCpuGkind={run[1]}', f'gNdsLabFourCpuKinds={word(kinds)}',
            f'gNdsLabP4Content={word(contents)}', f'gNdsLabFourCpuTwo={two}'] + args.set
    s = ['set pagination off', 'set confirm off', 'set remotetimeout 60',
         f'target remote 127.0.0.1:{port}', 'set remote X-packet off', 'tbreak main', 'continue']
    s += [f'set variable {x}' for x in sets]
    for f in ('ndsSyMallocOverflowHalt', '__excpt_entry', 'ndsAudioStorageInitHalt'):
        s += [f'break {f}', 'commands', 'silent',
              f'printf "FAULT {f} pc=%08x lr=%08x frame=%u\\n",$pc,$lr,gNdsBattlePlayablePacingPresentedFrames',
              'bt 8', 'kill', 'quit 1', 'end']
    s += ['break ndsBattlePlayableTickHudSparseMarker', 'set $ring = $bpnum']
    n = len(BUCKETS)
    shots = sorted(args.shots)
    for i in range((args.frames + 31) // 32):
        # A frame is on the screens once the VBlank after its swap has passed: the
        # engine draws it between the two.
        while shots and shots[0] < (i + 1) * 32:
            f = shots.pop(0)
            s += [f'tbreak ndsBattlePlayableFrameCompleteMarker if gNdsBattlePlayablePacingPresentedFrames == {f}',
                  'continue',
                  'set $shown = (sNdsPresentLeadPending ? sNdsPresentLeadSwap : sVBlankCount) + 1',
                  'tbreak ndsPlatformVBlankInterrupt if sVBlankCount >= $shown', 'continue',
                  f'printf "SHOT {f} vblank=%u\\n",sVBlankCount',
                  f'shell {sys.executable} {__file__} --picture {pid} {shot_dir(args, run)}/f{f:04d}.png']
        s += ['continue',
              f'printf "RING {i} %u %u %u\\n",sBattleTickHudRingHead,sBattleTickHudRingCount,'
              'gNdsBattlePlayablePacingPresentedFrames',
              f'dump binary memory {d}ring{i}.bin &sBattleTickHudRing[0][0] &sBattleTickHudRing[{n}][0]']
    for x in ['gNdsNativeFailureLabCount', 'gNdsTaskmanGeneralHeapFreeMin', 'gNdsAnimCacheMisses'] + args.extra:
        s += [f'printf "EXTRA {x}=%u\\n",{x}']
    b = 'gNdsBattlePlayablePacingPresentIntervalBucket'
    s += [f'printf "VBI %u %u %u %u %u\\n",{b}[1],{b}[2],{b}[3],{b}[4],{b}[5]', 'kill', 'quit']
    return '\n'.join(s) + '\n'


def play(d, port, rom, elf, run, args):
    for f in os.listdir(d):
        if f.startswith('ring'):
            os.remove(d + f)
    show = HIDE
    if args.shots:
        os.makedirs(shot_dir(args, run), exist_ok=True)
        show = subprocess.STARTUPINFO()
        show.dwFlags |= subprocess.STARTF_USESHOWWINDOW
        show.wShowWindow = 7        # minimized, never activated; picture() parks it off the desktop
    e = subprocess.Popen([d + 'melonDS.exe', rom], cwd=d, startupinfo=show,
                         creationflags=subprocess.BELOW_NORMAL_PRIORITY_CLASS,
                         stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        for _ in range(240):
            if listening(port):
                break
            time.sleep(0.5)
        with open(d + 'run.gdb', 'w') as f:
            f.write(script(d, port, e.pid, run, args))
        p = subprocess.run([GDB, '-q', '-batch', '-x', d + 'run.gdb', elf], capture_output=True, text=True,
                           startupinfo=HIDE, timeout=args.timeout)
        with open(d + 'run.out', 'w') as f:
            f.write(p.stdout + p.stderr)
        return p.stdout
    finally:
        if e.poll() is None:
            e.kill()
        e.wait()


def rows_of(d, text):
    rows = {}
    for m in re.finditer(r'RING (\d+) (\d+) (\d+) (\d+)', text):
        i, head, count, frame = map(int, m.groups())
        raw = open(f'{d}ring{i}.bin', 'rb').read()
        width = len(raw) // 4 // len(BUCKETS)
        a = struct.unpack(f'<{len(raw) // 4}I', raw)
        for j in range(min(count, width - 1) if count == width else count):
            slot = (head - 1 - j) % width
            rows.setdefault(frame - j, [a[b * width + slot] for b in range(len(BUCKETS))])
    return rows


def write_csv(path, rows):
    work, hud = BUCKETS.index('WORK'), BUCKETS.index('HUD')
    with open(path, 'w', newline='\n') as f:
        f.write('frame,' + ','.join(BUCKETS) + ',WORK-H,WRAPFIX\n')
        for x in sorted(rows):
            if x < 2:
                continue
            r = rows[x]
            fix = 0
            # A present whose timer read wrapped: ALL is 2^22 too large.
            over = r[0] - (1 << 22)
            if over >= 0 and round(over / 560190) >= 1 and \
                    abs(over / 560190 - round(over / 560190)) * 560190 < 4096:
                r = [v - (1 << 22) if (b < len(BUCKETS) - 7 and v >= 1 << 22) else v for b, v in enumerate(r)]
                fix = 1
            f.write(f'{x},' + ','.join(map(str, r)) + f',{r[work] - r[hud]},{fix}\n')


def quantile(v, p):
    v = sorted(v)
    return v[int(p * (len(v) - 1))] if v else 0


def summary(name, rows, text, seconds):
    body = [rows[x] for x in sorted(rows) if x >= 262]
    col = {b: [r[i] for r in body] for i, b in enumerate(BUCKETS)}
    draw = [m for m in col['MISC']]
    vbi = re.findall(r'VBI (.*)', text)
    fault = re.findall(r'FAULT.*', text)
    extra = ' '.join(re.findall(r'EXTRA (\S+)', text))
    return (f'{name:22} n {len(body):5}  WORK p50 {quantile(col["WORK"], .5):8} p95 {quantile(col["WORK"], .95):8}  '
            f'SRC p50 {quantile(col["SRC"], .5):7} p95 {quantile(col["SRC"], .95):7}  '
            f'MISC p50 {quantile(draw, .5):7} p95 {quantile(draw, .95):7}  '
            f'vbi1-5 {vbi[0] if vbi else "?"}  {extra} {" ".join(fault)} [{seconds:.0f}s]')


def load(path):
    with open(path) as f:
        return {int(r['frame']): r for r in csv.DictReader(f)}


def compare(out, base, tag):
    totals = []
    for f in sorted(os.listdir(out)):
        if not (f.startswith(tag + '-') and f.endswith('.csv')):
            continue
        run = f[len(tag) + 1:]
        if not os.path.exists(f'{out}/{base}-{run}'):
            continue
        a, b = load(f'{out}/{base}-{run}'), load(f'{out}/{f}')
        both = [x for x in sorted(a) if x in b]
        same = [x for x in both if (a[x]['DGSA'], a[x]['DGSB']) == (b[x]['DGSA'], b[x]['DGSB'])]
        first = next((x for x in both if x not in set(same)), None)
        w = [(int(a[x]['WORK']), int(b[x]['WORK'])) for x in same if x >= 262]
        if not w:
            print(f'{run}: no common frames (first digest difference at {first})')
            continue
        d = [y - x for x, y in w]
        p95 = quantile([y for _, y in w], .95) - quantile([x for x, _ in w], .95)
        totals.append((statistics.median(d), statistics.mean(d), p95, 100 * statistics.median(d) / statistics.median([x for x, _ in w])))
        print(f'{run[:-4]:22} P50 {quantile([x for x, _ in w], .5):8} P95 {quantile([x for x, _ in w], .95):8}  '
              f'paired median {statistics.median(d):+9.0f}  mean {statistics.mean(d):+9.0f}  P95 {p95:+8}  '
              f'state equal {100 * len(same) / len(both):.1f}%' + (f' FIRST DIFF @{first}' if first else ''))
    if totals:
        m = [statistics.mean(c) for c in zip(*totals)]
        print(f'AVERAGE  paired median {m[0]:+.0f} ({m[3]:+.2f}%)  mean {m[1]:+.0f}  P95 {m[2]:+.0f}')


def compare_shots(out, base, tag):
    """Each picture of TAG against BASE's: the pixels that differ, by screen, and a
    side-by-side (base, new, the difference in white) of each pair that does."""
    from PIL import Image, ImageChops
    root = f'{out}/shots'
    if not os.path.isdir(root):
        return
    for run in sorted(os.listdir(root)):
        if not run.startswith(tag + '-') or not os.path.isdir(f'{root}/{base}-{run[len(tag) + 1:]}'):
            continue
        old, new, line = f'{root}/{base}-{run[len(tag) + 1:]}', f'{root}/{run}', []
        for f in sorted(os.listdir(new)):
            if not re.fullmatch(r'f\d+\.png', f) or not os.path.exists(f'{old}/{f}'):
                continue
            a, b = Image.open(f'{old}/{f}').convert('RGB'), Image.open(f'{new}/{f}').convert('RGB')
            d = ImageChops.difference(a, b)
            mask = d.convert('L').point(lambda v: 255 if v else 0)
            top = sum(1 for v in mask.crop((0, 0, 256, 192)).tobytes() if v)
            low = sum(1 for v in mask.crop((0, 192, 256, 384)).tobytes() if v)
            line.append(f'{f[1:-4]}:{top}/{low} (max {max(m[1] for m in d.getextrema())})')
            if top or low:
                sheet = Image.new('RGB', (256 * 3 + 16, 384), (255, 0, 255))
                for i, im in enumerate((a, b, mask.convert('RGB'))):
                    sheet.paste(im, (264 * i, 0))
                sheet.save(f'{new}/diff-{f}')
        print(f'{run}: pixels that differ, top/bottom screen: ' + ', '.join(line))


def main():
    if len(sys.argv) == 4 and sys.argv[1] == '--picture':
        image = picture(int(sys.argv[2]))
        if image is not None:
            image.save(sys.argv[3])
        return
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('build')
    p.add_argument('tag')
    p.add_argument('runs')
    p.add_argument('--frames', type=int, default=960)
    p.add_argument('--set', action='append', default=[])
    p.add_argument('--extra', action='append', default=[])
    p.add_argument('--shots', type=lambda v: [int(x) for x in v.split(',') if x], default=[])
    p.add_argument('--jobs', type=int, default=2)
    p.add_argument('--out', default=f'{LAB}/builds/bench')
    p.add_argument('--timeout', type=int, default=1500)
    p.add_argument('--compare', default='')
    args = p.parse_args()
    os.makedirs(args.out, exist_ok=True)
    if args.runs != '-':
        d = build_dir(args.build)
        rom, elf = f'{d}/{TARGET}.nds', f'{d}/{TARGET}.elf'
        queue = [r.split(':') for r in args.runs.split(',')]
        lock = threading.Lock()

        def worker():
            while True:
                with lock:
                    if not queue:
                        return
                    run = queue.pop(0)
                name = run_name(args, run)
                with emulator_slot() as place:
                    t0 = time.time()
                    port = 4960 + 4 * place
                    folder = emulator(place, port)
                    try:
                        text = play(folder, port, rom, elf, run, args)
                    except subprocess.TimeoutExpired:
                        print(f'{name} TIMEOUT', flush=True)
                        continue
                    rows = rows_of(folder, text)
                write_csv(f'{args.out}/{name}.csv', rows)
                print(summary(name, rows, text, time.time() - t0), flush=True)

        threads = [threading.Thread(target=worker) for _ in range(max(1, args.jobs))]
        for t in threads:
            t.start()
        for t in threads:
            t.join()
    if args.compare:
        compare(args.out, args.compare, args.tag)
        compare_shots(args.out, args.compare, args.tag)


if __name__ == '__main__':
    main()
