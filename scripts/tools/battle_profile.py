"""What battles run, for the compiler: GCC auto-profiles made from recorded matches.

  python scripts/tools/battle_profile.py record BUILD DIR [NAME...]
  python scripts/tools/battle_profile.py make BUILD OUTDIR DIR [--hot SHARE] [--rare RUNS] [--symbolizer EXE]

A frame runs some 120 KB of main-RAM code, most of it once or twice, through an 8 KB
instruction cache, and fetching a line of it costs two to three times what running it
does. With a record of how often every line of source ran, GCC keeps a function's idle
branches out of its busy path, inlines what is called often and nothing else, and
compiles what no battle runs for size.

record  plays MATCHES on a gate ROM with NDS_CPU_PROFILE=1 under the call-tree melonDS
        (calltree/README.md), each from power-on: the loading is in it too, so that
        code only a load runs does not pass for unused. Every fighter plays twice,
        every stage once, one-on-one matches bring the high-detail models. One CSV a
        match in DIR (about 70 seconds each); those that are there are kept.
make    turns the counts of every CSV in DIR into OUTDIR/<compile unit>.afdo, the
        format GCC 15 reads: each source line's highest count, inlined bodies under
        their callers. Functions of these units that nothing ran are listed with no
        counts, which has GCC compile them for size. BUILD's ELF and map must be the
        ones that were recorded. Needs llvm-symbolizer (LLVM-MinGW has it).

GCC takes every line with a count for hot, however small the count, and lets a call there
grow the code: with all that ever ran in twenty matches the image grew by 43 KB. And what a
frame runs once or less starts from an empty cache each time and costs what it is long. So a
function counts only if in some match a frame ran at least --hot of its own instructions
(0.3); the rest go with those that never ran. Within the others a line that runs in fewer
than --rare of the frames (0.02) is an idle one.

The build picks the files up from NDS_BATTLE_PROFILE (mk/rules_link.mk). One file a
unit, because GCC refuses a profile another compile has open; a unit without one is
compiled as ever. Lines count from their function's first one, so a profile outlives
edits elsewhere; a function rewritten since is compiled by stale counts, correct but
no better than without. Make it anew after a merge that moves much code, then choose
ITCM and DTCM again (fastmem_select.py): inlining changes what is worth a place there.
"""
import argparse
import bisect
import collections
import csv
import glob
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bench                                                    # noqa: E402

BIN = 'C:/devkitPro/devkitARM/bin/arm-none-eabi-'
FRAMES = 1500
# P4 content id -> the fighter kind it is set up as (common.ps1 has the same table).
PARENT = {1: 1, 2: 7, 3: 1, 4: 6, 5: 7, 6: 7, 7: 0, 8: 1, 9: 0, 10: 0, 11: 7, 13: 1, 14: 7, 15: 0, 16: 10, 17: 0,
          18: 7, 19: 7, 20: 1}
# fighters (a kind, or cN for a content), stage, item rate (3 middle, 4 high, 5 very high)
MATCHES = {
    'm00': ('0 1 2 3', 0, 3), 'm01': ('4 5 6 7', 1, 4), 'm02': ('8 9 10 11', 2, 3), 'm03': ('c1 c2 c3 c4', 3, 4),
    'm04': ('c5 c6 c7 c8', 4, 3), 'm05': ('c9 c10 c11 c13', 5, 4), 'm06': ('c14 c15 c16 c17', 6, 3),
    'm07': ('c18 c19 c20 c1', 7, 4), 'm08': ('5 8 9 11', 8, 5), 'm09': ('0 3 6 10', 13, 3),
    'm10': ('c2 c4 c6 c8', 14, 4), 'm11': ('c10 c13 c15 c17', 16, 3), 'm12': ('2 4 7 1', 41, 4),
    'm13': ('c3 c5 c9 c14', 42, 3), 'm14': ('c7 c11 c16 c18', 43, 4), 'm15': ('c19 c20 1 0', 1, 4),
    'd0': ('0 1', 44, 3), 'd1': ('5 8', 12, 4), 'd2': ('c19 c20', 6, 3), 'd3': ('9 11', 3, 5),
}


def slots(who):
    kinds, contents = [], []
    for x in who.split():
        c = int(x[1:]) if x[0] == 'c' else 0
        kinds.append(PARENT[c] if c else int(x))
        contents.append(c)
    two = 1 if len(kinds) == 2 else 0
    return (kinds + [255] * 4)[:4], (contents + [0] * 4)[:4], two


def record(args):
    out = os.path.abspath(args.dir).replace('\\', '/')      # the emulator starts in its own folder
    os.makedirs(out, exist_ok=True)
    d = bench.build_dir(args.build)
    rom, elf = f'{d}/{bench.TARGET}.nds', f'{d}/{bench.TARGET}.elf'
    for name in args.names or MATCHES:
        who, stage, rate = MATCHES[name]
        if os.path.exists(f'{out}/{name}.csv'):
            continue
        kinds, contents, two = slots(who)
        # The window's start is a frame that never comes, so nothing resets the count
        # from power-on; its end is FRAMES.
        start = 0xF0000000
        words = {'gNdsLabFourCpuGkind': stage, 'gNdsLabFourCpuKinds': bench.word(kinds),
                 'gNdsLabP4Content': bench.word(contents), 'gNdsLabFourCpuTwo': two, 'gNdsLabItemRate': rate,
                 'gNdsBattlePace': 0, 'gNdsBattleExactTicks': 1, 'gNdsCpuProfileStart': start,
                 'gNdsCpuProfileFrames': (FRAMES - start) & 0xffffffff}
        with bench.emulator_slot() as place:
            port = 4960 + 4 * place
            folder = bench.emulator(place, port, bench.PATCHED)
            bench.need_rom(rom)
            t0 = time.time()
            env = dict(os.environ, MELONDS_ARM9_PROFILE_CSV=f'{out}/{name}.part')
            env.pop('MELONDS_ARM9_PROFILE_SYMS', None)
            e = subprocess.Popen([folder + 'melonDS.exe', rom], cwd=folder, startupinfo=bench.HIDE, env=env,
                                 creationflags=subprocess.BELOW_NORMAL_PRIORITY_CLASS,
                                 stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            try:
                for _ in range(240):
                    if bench.listening(port):
                        break
                    time.sleep(0.5)
                s = ['set pagination off', 'set confirm off', 'set remotetimeout 60',
                     f'target remote 127.0.0.1:{port}', 'set remote X-packet off', 'tbreak main', 'continue']
                s += [f'set variable {k}={v}' for k, v in words.items()]
                s += ['tbreak ndsBattlePlayableFrameCompleteMarker if '
                      f'gNdsBattlePlayablePacingPresentedFrames == {FRAMES + 3}', 'continue',
                      'printf "END %u\\n",gNdsBattlePlayablePacingPresentedFrames', 'kill', 'quit']
                with open(folder + 'run.gdb', 'w') as f:
                    f.write('\n'.join(s) + '\n')
                r = subprocess.run([bench.GDB, '-batch', '-nx', '-x', folder + 'run.gdb', elf],
                                   capture_output=True, text=True, timeout=1500, startupinfo=bench.HIDE)
            finally:
                if e.poll() is None:
                    e.kill()
                e.wait()
        done = f'END {FRAMES + 3}' in r.stdout and os.path.exists(f'{out}/{name}.part')
        if done:
            os.replace(f'{out}/{name}.part', f'{out}/{name}.csv')
        for rest in (f'{out}/{name}.regions.part', f'{out}/{name}.meta.txt'):
            if os.path.exists(rest):
                os.remove(rest)
        print(f'{name} {who}, stage {stage}, items {rate}: {"" if done else "NOT RECORDED "}'
              f'{time.time() - t0:.0f} s', flush=True)


class Inst:
    """A function's counts: by source position, and those of the bodies inlined into it."""
    __slots__ = ('name', 'head', 'pos', 'calls')

    def __init__(self, name):
        self.name, self.head, self.pos, self.calls = name, 0, {}, {}

    def merge(self, other):
        self.head += other.head
        for k, v in other.pos.items():
            self.pos[k] = self.pos.get(k, 0) + v
        for k, c in other.calls.items():
            self.calls.setdefault(k, Inst(c.name)).merge(c)

    def inlined(self):
        for c in self.calls.values():
            if not c.head:
                c.head = max(c.pos.values(), default=0)
            yield c
            yield from c.inlined()


def write(path, roots):
    """GCC 15's auto-profile file: a string table, then the functions (gcc/auto-profile.cc)."""
    names, index = ['?'], {}

    def name_id(n):
        if n not in index:
            index[n] = len(names)
            names.append(n)
        return index[n]

    def u32(v):
        return struct.pack('<I', v & 0xffffffff)

    def u64(v):
        return struct.pack('<II', v & 0xffffffff, v >> 32)

    def body(i):
        o = [u32(name_id(i.name)), u32(len(i.pos)), u32(len(i.calls))]
        o += [u32(k) + u32(0) + u64(v) for k, v in sorted(i.pos.items())]
        o += [u32(k) + body(c) for (k, _), c in sorted(i.calls.items())]
        return b''.join(o)

    functions = b''.join(u64(r.head) + body(r) for r in roots)
    strings = b''.join(u32(len(n) + 1) + n.encode() + b'\0' for n in names)
    with open(path, 'wb') as f:
        f.write(u32(0x67636461) + u32(2) + u32(0))
        f.write(u32(0xaa000000) + u32((len(strings) + 4) // 4) + u32(len(names)) + strings)
        f.write(u32(0xac000000) + u32((len(functions) + 4) // 4) + u32(len(roots)) + functions)
        f.write(u32(0xae000000) + u32(1) + u32(0))


def functions_of(elf):
    text = subprocess.run([BIN + 'nm.exe', '-S', elf], capture_output=True, text=True, check=True).stdout
    best = {}
    for line in text.splitlines():
        p = line.split()
        if len(p) == 4 and p[2] in 'tTwW':
            a, size = int(p[0], 16) & ~1, int(p[1], 16)
            if size and (a not in best or size > best[a][0]):
                best[a] = (size, p[3])
    return [(a, *best[a]) for a in sorted(best)]


def unit_finder(path):
    """address -> the compile unit (an object file's name without .o); None for an archive's member."""
    with open(path, encoding='utf-8', errors='replace') as f:
        text = f.read()
    text = text[text.index('Linker script and memory map'):]
    parts = sorted((int(a, 16), int(s, 16), o.strip().replace('\\', '/').split('/')[-1]) for a, s, o in
                   re.findall(r'^ \.[^\s]+\s+0x([0-9a-f]+)\s+0x([0-9a-f]+) (.+)$', text, re.M) if int(s, 16))
    starts = [p[0] for p in parts]

    def find(a):
        i = bisect.bisect_right(starts, a) - 1
        if i < 0 or a >= parts[i][0] + parts[i][1]:
            return None
        o = parts[i][2]
        return o[:-2] if o.endswith('.o') and '(' not in o else None
    return find


def make(args):
    d = bench.build_dir(args.build)
    elf = f'{d}/{bench.TARGET}.elf'
    tool = args.symbolizer or shutil.which('llvm-symbolizer')
    if not tool:
        found = glob.glob(os.path.expandvars(r'%LOCALAPPDATA%\Microsoft\WinGet\Packages\*LLVM-MinGW*\*\bin') +
                          r'\llvm-symbolizer.exe')
        tool = found[0] if found else sys.exit('llvm-symbolizer is not on the PATH (--symbolizer EXE)')
    runs = sorted(glob.glob(f'{args.dir}/*.csv'))
    if not runs:
        sys.exit(f'no recordings in {args.dir}')
    functions = functions_of(elf)
    starts = [f[0] for f in functions]
    count = collections.Counter()
    ran, hot = set(), set()
    for path in runs:
        spent = collections.Counter()
        with open(path, newline='') as f:
            for row in csv.DictReader(f):
                a, n = int(row['pc'], 16), int(row['instructions'])
                i = bisect.bisect_right(starts, a) - 1
                if n and i >= 0 and a < functions[i][0] + functions[i][1]:
                    count[a] += n
                    # In shares of the function, whichever of the two widths its instructions have.
                    spent[i] += n * (4 if row['mode'] == 'arm' else 2) / functions[i][1]
        ran.update(spent)
        hot.update(i for i, share in spent.items() if share >= args.hot * FRAMES)
    rare = args.rare * FRAMES * len(runs)
    # Every instruction of a function that ran: a line without a count is an idle one.
    text = subprocess.run([BIN + 'objdump.exe', '-d', elf], capture_output=True, text=True, errors='replace').stdout
    want = []
    for m in re.finditer(r'^\s*([0-9a-f]+):\t[0-9a-f ]+\t(\S+)', text, re.M):
        a = int(m[1], 16)
        i = bisect.bisect_right(starts, a) - 1
        if i in ran and a < functions[i][0] + functions[i][1] and not m[2].startswith('.'):
            want.append((a, i))
    del text
    lines = subprocess.run([tool, f'--obj={elf}', '--inlines', '--output-style=JSON'], capture_output=True, text=True,
                           input='\n'.join(f'0x{a:x}' for a, _ in want) + '\n').stdout.splitlines()

    def plain(name):
        return name.split('.')[0]

    def offset(frame):
        return ((frame['Line'] - frame['StartLine']) & 0xffff) << 16 | (frame.get('Discriminator', 0) & 0xffff)

    copies = {}
    for (a, i), line in zip(want, lines):
        frames = json.loads(line)['Symbol']
        if not frames or any(not x['Line'] or not x['StartLine'] for x in frames):
            continue
        if i not in copies:
            copies[i] = Inst(plain(frames[-1]['FunctionName']))
            copies[i].head = count.get(functions[i][0], 0)
        at = copies[i]
        for k in range(len(frames) - 1, 0, -1):
            key = (offset(frames[k]), plain(frames[k - 1]['FunctionName']))
            at = at.calls.setdefault(key, Inst(key[1]))
        o = offset(frames[0])
        at.pos[o] = max(at.pos.get(o, 0), count[a] if count[a] >= rare else 0)
    unit_of = unit_finder(elf[:-4] + '.map')
    units = collections.defaultdict(list)
    for i, r in copies.items():
        if i not in hot:
            continue
        u = unit_of(functions[i][0])
        if u:
            units[u].append(r)
    idle = idle_bytes = 0
    known = {u: {r.name for r in rs} for u, rs in units.items()}
    for i, (a, size, name) in enumerate(functions):
        u, n = unit_of(a), plain(name)
        if i not in hot and u in units and n not in known[u] and re.fullmatch(r'\w+', n):
            known[u].add(n)
            units[u].append(Inst(n))
            idle += 1
            idle_bytes += size
    os.makedirs(args.outdir, exist_ok=True)
    for f in glob.glob(f'{args.outdir}/*.afdo'):
        os.remove(f)
    total = 0
    for u, rs in units.items():
        roots, final = {}, {}
        for r in rs:
            roots.setdefault(r.name, Inst(r.name)).merge(r)
        # An inlined body counts for its function's own copy too, should this compile not
        # inline it. (Into trees of their own: a merge must not move what is still to be read.)
        for r in roots.values():
            final.setdefault(r.name, Inst(r.name)).merge(r)
            for c in r.inlined():
                final.setdefault(c.name, Inst(c.name)).merge(c)
        path = f'{args.outdir}/{u}.afdo'
        write(path, sorted(final.values(), key=lambda r: r.name))
        total += os.path.getsize(path)
    print(f'{len(runs)} matches; {len(ran)} functions ran, {len(hot)} count; {idle} of the same units for size ({idle_bytes} B); '
          f'{len(units)} units, {total} B in {args.outdir}')


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    c = p.add_subparsers(dest='what', required=True)
    a = c.add_parser('record')
    a.add_argument('build')
    a.add_argument('dir')
    a.add_argument('names', nargs='*')
    a = c.add_parser('make')
    a.add_argument('build')
    a.add_argument('outdir')
    a.add_argument('dir')
    a.add_argument('--symbolizer', default='')
    a.add_argument('--hot', type=float, default=0.3)
    a.add_argument('--rare', type=float, default=0.02)
    args = p.parse_args()
    (record if args.what == 'record' else make)(args)


if __name__ == '__main__':
    main()
