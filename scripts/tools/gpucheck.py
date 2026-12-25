"""What the 3D engine is given, checked by a patched melonDS (scripts/tools/gpucheck/README.md).

  python scripts/tools/gpucheck.py run BUILD TAG ROSTER:STAGE [--frames N] [--set NAME=VALUE]... [--exe MELONDS]
      a match of a gate ROM with the checkers on, files in builds/gpucheck/TAG.*, and what they found
  python scripts/tools/gpucheck.py env ELF FOLDER
      the variables for any other runner (a walk ROM under probe_session.ps1), as PowerShell lines
  python scripts/tools/gpucheck.py words FILE.sum [ELF]      broken rules of the command words, with the writers' names
  python scripts/tools/gpucheck.py banks FILE                shown polygons that read a bank which is no texture memory
  python scripts/tools/gpucheck.py alpha FILE                the scenes with the alpha test on
  python scripts/tools/gpucheck.py textures FILE PNG [--numbers A,B] [--frames FROM-TO]    the textures as a sheet
  python scripts/tools/gpucheck.py compare OLD NEW PNG       the textures that only NEW has
  python scripts/tools/gpucheck.py halves FILE [PNG]         textures that look like an image half as wide, misread
  python scripts/tools/gpucheck.py tiles                     tiles of the generated owners larger than their image
  python scripts/tools/gpucheck.py stopped FILE              what became of the game when its 3D engine stopped (--stop)

run and env take --checks words,banks,textures,alpha (all of them by default) and --shots (pictures around polygons
without a bank). With --stop HOW,PICTURE[,COMMANDS] they let the 3D engine stop instead (melonds-gpustop.patch), and
with --scene N of env the PICTURE counts from the entry into that scene. run, words, banks and stopped end with 1 when
they found a fault."""
import argparse
import bisect
import collections
import glob
import os
import re
import struct
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))).replace('\\', '/')
NM = 'C:/devkitPro/devkitARM/bin/arm-none-eabi-nm.exe'
CHECKS = ('words', 'banks', 'textures', 'alpha')
SCENE, PICTURE = 'gSCManagerSceneData', 'gNdsBattlePlayablePacingPresentedFrames'
MAGIC = 0x58545847          # 'GXTX'
STOPS = ('dead', 'empties', 'clear', 'shifted', 'power', 'halves')
KINDS = {1: 'A3I5', 2: '4 colours', 3: '16 colours', 4: '256 colours', 5: 'compressed', 6: 'A5I3', 7: 'direct'}


def symbols(elf):
    out = subprocess.run([NM, '-n', elf], capture_output=True, text=True, check=True).stdout
    return [(int(p[0], 16), p[1], p[2]) for p in (line.split() for line in out.splitlines()) if len(p) == 3]


def variables(elf, base, checks, shots, stop='', scene=0):
    """The checkers' variables for one run: the files BASE.words, .banks and so on, and the two addresses."""
    where = {name: address for address, _, name in symbols(elf)}
    if stop:
        return {'MELONDS_GXSTOP': stop, 'MELONDS_GXSTOP_LOG': f'{base}.stop', 'MELONDS_GXSTOP_QUEUE': f'{base}.queue',
                'MELONDS_GXSTOP_COUNTER': f'{where[PICTURE]:08X}',
                'MELONDS_GXSTOP_SCENE': f'{where[SCENE]:08X}' + (f',{scene}' if scene else '')}
    env = {f'MELONDS_GXCHECK_{c.upper()}': f'{base}.{c}' for c in checks}
    if shots:
        env['MELONDS_GXCHECK_BANKS_SHOTS'] = f'{base}-shot'
    for variable, name in (('SCENE', SCENE), ('PICTURE', PICTURE)):
        if name in where:
            env[f'MELONDS_GXCHECK_{variable}'] = f'{where[name]:08X}'
    return env


# ---------------------------------------------------------------- the command words

def words(path, elf=None):
    """(lines of the report, number of faults) of a .sum file."""
    table = [(a, n) for a, kind, n in symbols(elf) if kind in 'tTwW'] if elf else []
    starts = [a for a, _ in table]

    def writer(pc, lr):
        if lr == '00000007':
            return 'the ARM7 (a file from the card)'
        at = int(pc, 16)
        i = bisect.bisect(starts, at) - 1
        return table[i][1] if i >= 0 and at - starts[i] < 0x8000 else pc

    lines, faults, rows = [], 0, collections.OrderedDict()
    text = open(path, encoding='utf-8').read()
    if not text.endswith('end\n'):
        sys.exit(f'{path}: cut off, the emulator was ended while it wrote')
    for line in text.splitlines():
        if line.startswith(('to frame', 'command words')):
            lines.append(line.strip())
        m = re.match(r'row n=(\d+) first=(\d+) picture=\d+ last=\d+ (fault|note) (.*?) by=. pc=(\w+) lr=(\w+)', line)
        if m:
            row = rows.setdefault((m[3], m[4]), [0, int(m[2]), collections.Counter()])
            row[0] += int(m[1])
            row[1] = min(row[1], int(m[2]))
            row[2][writer(m[5], m[6])] += int(m[1])
    for (kind, rule), (count, first, who) in sorted(rows.items(), key=lambda r: (r[0][0], -r[1][0])):
        faults += count if kind == 'fault' else 0
        names = ', '.join(f'{n} {c}' for n, c in who.most_common(3))
        lines.append(f'{kind:5} {count:9} {rule}, from frame {first}: {names}')
    lines.append(f'{faults} faults' if faults else 'no fault')
    return lines, faults


def banks(path):
    """(lines, number of shown polygons without a bank)."""
    last = {}
    line_of = re.compile(r'(?:sum|new) (SHOWN|hidden) (.) (scene \w+ param \w+ palette \w+)'
                         r'(?: : (\d+) polygons, frames (\d+) to (\d+)| .*frame (\d+))')
    for line in open(path, encoding='utf-8'):
        m = line_of.match(line)
        if m:
            last[m[1], m[2], m[3]] = (int(m[4] or 1), int(m[5] or m[7]), int(m[6] or m[7]))
    shown = {k: v for k, v in last.items() if k[0] == 'SHOWN'}
    lines = [f'{"texels" if what == "T" else "palette"} {row}: {n} polygons, frames {a} to {b}'
             for (_, what, row), (n, a, b) in sorted(shown.items(), key=lambda r: r[1][1])]
    total = sum(v[0] for v in shown.values())
    lines.append(f'{total} shown polygons without a bank, {len(shown)} kinds; '
                 f'{sum(v[0] for k, v in last.items() if k[0] == "hidden")} under a held or dark picture')
    return lines, total


def alpha(path):
    """The scenes with a test that hides something: one with reference 0 takes only what is clear already."""
    scenes, first = collections.Counter(), []
    for line in open(path, encoding='utf-8'):
        m = re.match(r'frame (\d+) scene (\d+) from (\d+): (on, below (\d+))?', line)
        if m and m[4] and int(m[5]):
            scenes[int(m[2]), int(m[5])] += 1
        if 'goes up with the test ON' in line and 'reference 0,' not in line:
            first.append(line.strip())
    lines = [f'scene {s}: on with reference {r}, {n} times' for (s, r), n in sorted(scenes.items())]
    return lines + first or ['never on']


# ---------------------------------------------------------------- the textures

def read_textures(path):
    raw, at, out = open(path, 'rb').read(), 0, []
    while at + 544 <= len(raw):
        magic, number, param, palette, frame, scene, size, _ = struct.unpack_from('<8I', raw, at)
        if magic != MAGIC:
            raise SystemExit(f'{path}: no texture at {at}')
        if at + 544 + size > len(raw):
            break                                       # the emulator was ended while it wrote
        out.append({'number': number, 'param': param, 'palette': palette, 'frame': frame, 'scene': scene,
                    'width': 8 << (param >> 20 & 7), 'height': 8 << (param >> 23 & 7), 'format': param >> 26 & 7,
                    'colours': struct.unpack_from('<256H', raw, at + 32), 'texels': raw[at + 544:at + 544 + size]})
        at += 544 + size
    return out


def pixels(t, back=(96, 0, 96)):
    """RGB of every texel as the DS shows it over BACK, its wrap and flip bits apart."""
    rgb = lambda c: tuple((c >> s & 31) * 255 // 31 for s in (0, 5, 10))
    over = lambda c, a: tuple((x * a + b * (31 - a)) // 31 for x, b in zip(c, back))
    colour, data, kind, clear = [rgb(c) for c in t['colours']], t['texels'], t['format'], t['param'] >> 29 & 1
    if kind == 1:
        out = [over(colour[b & 31], (b >> 5) * 4 + (b >> 6)) for b in data]
    elif kind == 6:
        out = [over(colour[b & 7], b >> 3) for b in data]
    elif kind == 7:
        out = [rgb(v) if v & 0x8000 else back for v in struct.unpack(f'<{len(data) // 2}H', data)]
    elif kind in (2, 3, 4):
        bits = {2: 2, 3: 4, 4: 8}[kind]
        index = [b >> s & (1 << bits) - 1 for b in data for s in range(0, 8, bits)]
        out = [back if clear and not i else colour[i] for i in index]
    else:
        out = [(255, 0, 0)] * (t['width'] * t['height'])
    return out[:t['width'] * t['height']]


def sheet(textures, path, scale=2, width=1500):
    """The textures beside each other, each under its number."""
    from PIL import Image, ImageDraw
    x = y = line = 0
    places, width = [], max([width] + [t['width'] * scale for t in textures])
    for t in textures:
        w, h = max(44, t['width'] * scale), t['height'] * scale + 12
        if x + w > width:
            x, y, line = 0, y + line + 4, 0
        places.append((t, x, y))
        x, line = x + w + 4, max(line, h)
    image = Image.new('RGB', (width, max(20, y + line)), (60, 60, 60))
    draw = ImageDraw.Draw(image)
    for t, x, y in places:
        one = Image.new('RGB', (t['width'], t['height']))
        one.putdata(pixels(t))
        image.paste(one.resize((t['width'] * scale, t['height'] * scale), Image.NEAREST), (x, y + 11))
        draw.text((x, y), str(t['number']), fill=(255, 255, 0))
    image.save(path)


def name(t):
    kind = KINDS.get(t['format'], '?')
    return f"{t['number']}: {t['width']}x{t['height']} {kind}, first in frame {t['frame']}, scene {t['scene']:04X}"


def compare(old, new):
    key = lambda t: (t['width'], t['height'], t['format'], t['texels'])
    before = {key(t) for t in old}
    return [t for t in new if key(t) not in before], len(before - {key(t) for t in new})


def doubled(rows):
    """How far the two halves of these rows are apart, against other ways to lay them: 1 when they are not alike."""
    w, h = len(rows[0]), len(rows)
    half, grey = w // 2, [g for r in rows for g in r]
    mean = sum(grey) / len(grey)
    if sum((g - mean) ** 2 for g in grey) / len(grey) < 64:
        return 1                                        # nearly one colour
    apart = lambda pairs: sum(abs(a - b) for a, b in pairs) / (half * h)
    same = apart((r[x], r[half + x]) for r in rows for x in range(half))
    if not same:
        return 1                                        # an image that repeats
    mirror = apart((r[x], r[w - 1 - x]) for r in rows for x in range(half))
    shifted = apart((r[x], r[half + (x + half // 2) % half]) for r in rows for x in range(half))
    down = sum(abs(a - b) for p, q in zip(rows, rows[1:]) for a, b in zip(p, q)) / (w * (h - 1))
    step = sum(abs(q[x] - p[half + x]) for p, q in zip(rows, rows[1:]) for x in range(half)) / (half * (h - 1))
    return same / max(1e-3, min(mirror, shifted)) if step <= down * 1.05 and same <= down * 0.8 else 1


def halves(textures):
    """[(score, texture)]: in some 16 rows the two halves are much alike without being equal, as two lines of an
    image half as wide are. (Not in all rows: behind a misread image lies what is its neighbour's.) PK Thunder's
    bursts were read so until 2026-12-24. Some real images are like that, too."""
    found = []
    for t in textures:
        w, h = t['width'], t['height']
        if w < 16:
            continue
        grey = [sum(p) / 3 for p in pixels(t, (0, 0, 0))]
        rows = [grey[y * w:(y + 1) * w] for y in range(h)]
        score = min(doubled(rows[y:y + 16]) for y in range(0, h, 16))
        if score < 0.4:
            found.append((score, t))
    return sorted(found, key=lambda f: f[0])


# ---------------------------------------------------------------- the tiles of the generated owners

def tiles(root=ROOT):
    """{(file, format, window, image, modes): how often}: windows (SetTileSize) larger than what the masks hold."""
    found = collections.Counter()
    mode = ('repeat', 'mirror', 'clamp', 'mirror+clamp')
    call = re.compile(r'RecordSetTile(Size)?\w*\(\s*\w+,\s*0x([0-9a-f]{8})u?,\s*0x([0-9a-f]{8})u?\)', re.I)
    for path in sorted(p for kind in ('inc', 'c') for p in glob.glob(f'{root}/src/nds/**/*.{kind}', recursive=True)):
        last = {}
        for size, a, b in call.findall(open(path, encoding='utf-8', errors='replace').read()):
            a, b = int(a, 16), int(b, 16)
            tile = b >> 24 & 7
            if not size:
                last[tile] = (a, b)
                continue
            if tile not in last:
                continue
            w0, w1 = last[tile]
            window = [((b >> s & 4095) - (a >> s & 4095) >> 2) + 1 for s in (12, 0)]
            image = [1 << m if m else w for m, w in zip((w1 >> 4 & 15, w1 >> 14 & 15), window)]
            if window[0] > image[0] or window[1] > image[1]:
                kind = ('RGBA', 'YUV', 'CI', 'IA', 'I', '?', '?', '?')[w0 >> 21 & 7] + str(4 << (w0 >> 19 & 3))
                where = os.path.relpath(path, root).replace('\\', '/')
                modes = f'{mode[w1 >> 8 & 3]} / {mode[w1 >> 18 & 3]}'
                found[where, kind, '{}x{}'.format(*window), '{}x{}'.format(*image), modes] += 1
    return found


# ---------------------------------------------------------------- an engine that stops

def stopped(path):
    """The log of melonds-gpustop.patch -> what the game did before and behind the stop, and whether the processor halted."""
    lines, part, halted = [], None, False
    line = re.compile(r'(.+) refresh=(\d+) swaps=(\d+) picture=(\d+) scene=(\d+) queue=(\d+)$')

    def close():
        if part and part['r1'] > part['r0'] and part['p1'] > part['p0']:
            speed = (part['p1'] - part['p0']) * 59.83 / (part['r1'] - part['r0'])
            lines.append(f"{part['what']}, scene {part['scene']}: {speed:.1f} pictures a second, {part['p0']} to {part['p1']}")

    for text in open(path, encoding='utf-8'):
        found = line.match(text.strip())
        if not found:
            continue
        what, refresh, _, picture, scene, queue = found[1], *map(int, found.groups()[1:])
        if what not in ('runs', 'stopped', 'halted'):
            close()
            part = None
            lines.append(f'{what} at picture {picture} of scene {scene}, refresh {refresh}, {queue} places taken')
            halted |= what == 'HALTS THE PROCESSOR'
        elif part and part['what'] == what and part['scene'] == scene and picture >= part['p1']:
            part.update(r1=refresh, p1=picture)
        else:
            close()
            part = dict(what=what, scene=scene, r0=refresh, r1=refresh, p0=picture, p1=picture)
    close()
    return lines, halted


def queue(path, elf=None):
    """By scene, how full a dead engine's queue would have been when the program noticed, and who wrote the last word."""
    names = [(a, n) for a, kind, n in symbols(elf) if kind in 'tT'] if elf else []
    starts = [a for a, _ in names]
    lines, over = [], 0
    for scene, places, pc, words in re.findall(r'scene=(\d+) places=(\d+) pc=(\w+) over=(\d+)', open(path, encoding='utf-8').read()):
        i = bisect.bisect(starts, int(pc, 16)) - 1
        lines.append(f'scene {scene}: at most {places} of 256 places, by {names[i][1] if i >= 0 else pc}'
                     + (f'; {words} WORDS WOULD HAVE HALTED THE PROCESSOR' if words != '0' else ''))
        over += int(words)
    return lines, over


# ---------------------------------------------------------------- a run

def frame(path):
    """The last frame a checker has summed up to in this file."""
    if not os.path.exists(path):
        return 0
    found = re.findall(r'^(?:to )?frame (\d+)\b', open(path, encoding='utf-8').read(), re.M)
    return int(found[-1]) if found else 0


def run(args):
    sys.path.insert(0, f'{ROOT}/scripts/tools')
    import bench
    exe = args.exe or f'{bench.MAIN}/emulators/melonds-gpucheck/melonDS.exe'
    if not os.path.exists(exe):
        sys.exit(f'{exe} is missing: scripts/tools/gpucheck/README.md')
    folder = bench.build_dir(args.build)
    rom, elf = f'{folder}/{bench.TARGET}.nds', f'{folder}/{bench.TARGET}.elf'
    out = f'{ROOT}/builds/gpucheck'
    os.makedirs(out, exist_ok=True)
    base = f'{out}/{args.tag}'
    sums = [f'{base}.{name}' for check, name in (('words', 'words.sum'), ('banks', 'banks'))
            if check in args.checks and not args.stop]
    for old in glob.glob(glob.escape(base) + '.*') + glob.glob(glob.escape(base) + '-shot-*'):
        os.remove(old)
    names, stage = args.run.split(':')
    kinds, contents, two = bench.roster(names)
    sets = [f'gNdsLabFourCpuGkind={stage}', f'gNdsLabFourCpuKinds={bench.word(kinds)}',
            f'gNdsLabP4Content={bench.word(contents)}', f'gNdsLabFourCpuTwo={two}'] + args.set
    with bench.emulator_slot() as place:
        port = 4960 + 4 * place
        home = bench.emulator(place, port, exe)
        bench.need_rom(rom)
        e = subprocess.Popen([home + 'melonDS.exe', rom], cwd=home, startupinfo=bench.HIDE,
                             env=dict(os.environ, **variables(elf, base, args.checks, args.shots, args.stop)),
                             creationflags=subprocess.BELOW_NORMAL_PRIORITY_CLASS,
                             stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try:
            for _ in range(240):
                if bench.listening(port):
                    break
                time.sleep(0.5)
            commands = ['set pagination off', 'set confirm off', 'set remotetimeout 60',
                        f'target remote 127.0.0.1:{port}', 'set remote X-packet off', 'tbreak main', 'continue',
                        *(f'set variable {s}' for s in sets),
                        f'tbreak ndsBattlePlayableFrameCompleteMarker if {PICTURE} >= {args.frames}', 'continue',
                        f'printf "END %u\\n", {PICTURE}', 'detach', 'quit']
            with open(home + 'gpucheck.gdb', 'w') as f:
                f.write('\n'.join(commands) + '\n')
            p = subprocess.run([bench.GDB, '-q', '-batch', '-x', home + 'gpucheck.gdb', elf], capture_output=True,
                               text=True, startupinfo=bench.HIDE, timeout=args.timeout)
            if 'END ' not in p.stdout:
                sys.exit(f'{args.tag}: the match did not reach picture {args.frames}\n' + (p.stdout + p.stderr)[-1500:])
            # The match goes on until the checkers have summed up what was played so far (every 600 frames).
            then, until = [frame(f) for f in sums], time.time() + 120
            while any(frame(f) <= t for f, t in zip(sums, then)) and time.time() < until and e.poll() is None:
                time.sleep(0.5)
        finally:
            if e.poll() is None:
                e.kill()
            e.wait()
    if args.stop:
        lines, halted = stopped(f'{base}.stop')
        places, over = queue(f'{base}.queue', elf) if os.path.exists(f'{base}.queue') else ([], 0)
        print('\n'.join(lines + places))
        return int(halted or over != 0)
    return report(base, elf, args.checks)


def report(base, elf, checks):
    bad = 0
    for check in checks:
        path = f'{base}.{check}' + ('.sum' if check == 'words' else '')
        print(f'== {check}')
        if not os.path.exists(path):
            print('   no file')
            bad = 1
            continue
        if check == 'words':
            lines, faults = words(path, elf)
        elif check == 'banks':
            lines, faults = banks(path)
        elif check == 'alpha':
            lines, faults = alpha(path), 0
        else:
            found, faults = read_textures(path), 0
            kinds = collections.Counter(KINDS.get(t['format'], '?') for t in found).most_common()
            lines = [f'{len(found)} textures: ' + ', '.join(f'{n} {k}' for k, n in kinds)]
            lines += [f'read at double width? {name(t)}, score {s:.2f}' for s, t in halves(found)]
        print('\n'.join('   ' + line for line in lines))
        bad |= faults != 0
    return int(bad)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(dest='what', required=True)

    def checks(text):
        if not set(text.split(',')) <= set(CHECKS):
            raise argparse.ArgumentTypeError(f'the checks are {",".join(CHECKS)}')
        return [c for c in CHECKS if c in text.split(',')]

    def stop(text):
        if not re.fullmatch(f'({"|".join(STOPS)}),\\d+(,\\d+)?', text):
            raise argparse.ArgumentTypeError(f'HOW,PICTURE[,COMMANDS], and HOW is one of {", ".join(STOPS)}')
        return text

    r = sub.add_parser('run')
    for a in ('build', 'tag', 'run'):
        r.add_argument(a)
    r.add_argument('--frames', type=int, default=1500)
    r.add_argument('--set', action='append', default=[])
    r.add_argument('--timeout', type=int, default=900)
    r.add_argument('--exe', help='the patched melonDS, if it is not in emulators/melonds-gpucheck')
    v = sub.add_parser('env')
    v.add_argument('elf')
    v.add_argument('folder')
    v.add_argument('--scene', type=int, default=0)
    for q in (r, v):
        q.add_argument('--checks', type=checks, default=list(CHECKS))
        q.add_argument('--shots', action='store_true')
        q.add_argument('--stop', type=stop, default='')
    q = sub.add_parser('words')
    q.add_argument('file')
    q.add_argument('elf', nargs='?')
    for a in ('banks', 'alpha'):
        sub.add_parser(a).add_argument('file')
    q = sub.add_parser('textures')
    q.add_argument('file')
    q.add_argument('png')
    q.add_argument('--numbers', default='')
    q.add_argument('--frames', default='')
    q = sub.add_parser('compare')
    for a in ('old', 'new', 'png'):
        q.add_argument(a)
    q = sub.add_parser('halves')
    q.add_argument('file')
    q.add_argument('png', nargs='?')
    sub.add_parser('tiles')
    sub.add_parser('stopped').add_argument('file')
    args = p.parse_args()
    if args.what == 'run':
        return run(args)
    if args.what == 'env':
        base = os.path.abspath(args.folder).replace('\\', '/') + '/gpucheck'
        os.makedirs(args.folder, exist_ok=True)
        env = variables(args.elf, base, args.checks, args.shots, args.stop, args.scene)
        print('\n'.join(f"$env:{k} = '{v}'" for k, v in env.items()))
    elif args.what == 'stopped':
        lines, halted = stopped(args.file)
        print('\n'.join(lines))
        return int(halted)
    elif args.what in ('words', 'banks'):
        lines, faults = words(args.file, args.elf) if args.what == 'words' else banks(args.file)
        print('\n'.join(lines))
        return int(faults != 0)
    elif args.what == 'alpha':
        print('\n'.join(alpha(args.file)))
    elif args.what == 'textures':
        found = read_textures(args.file)
        if args.numbers:
            found = [t for t in found if t['number'] in {int(n) for n in args.numbers.split(',')}]
        if args.frames:
            a, b = map(int, args.frames.split('-'))
            found = [t for t in found if a <= t['frame'] <= b]
        sheet(found, args.png)
        print(f'{len(found)} textures')
    elif args.what == 'compare':
        only, gone = compare(read_textures(args.old), read_textures(args.new))
        sheet(only, args.png)
        print(f'{len(only)} textures only in the new file, {gone} only in the old one')
        print('\n'.join(name(t) for t in only))
    elif args.what == 'halves':
        found = halves(read_textures(args.file))
        if args.png:
            sheet([t for _, t in found], args.png)
        print('\n'.join(f'{s:.2f} {name(t)}' for s, t in found) or 'none')
    else:
        for (path, kind, window, image, modes), n in sorted(tiles().items()):
            print(f'{n} {path}: {kind}, window {window}, image {image}, {modes}')
    return 0


if __name__ == '__main__':
    sys.exit(main())
