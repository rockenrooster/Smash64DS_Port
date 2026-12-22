"""Where a frame's time goes, by call tree: a profiling gate ROM on the call-tree
melonDS (scripts/tools/calltree/README.md), its cost read inclusively.

  python scripts/tools/calltree.py run BUILD TAG ROSTER:STAGE [--start 400] [--frames 200]
         [--set NAME=VALUE]...
  python scripts/tools/calltree.py tree TAG [--root FUNCTION] [--min 1500] [--depth 40]
  python scripts/tools/calltree.py flat TAG [--top 60] [--incl] [--under FUNCTION]
         [--without FUNCTION,...]     (one subtree's functions, some of its parts left out)
  python scripts/tools/calltree.py who TAG FUNCTION        (its callers, and what it calls)

BUILD is a gate ROM built with -Extra NDS_CPU_PROFILE=1. Rosters are bench.py's.
Every number is ticks (cpuGetTiming: ARM9 cycles / 2) a presented frame; a VBlank is
560,190. `run` writes builds/bench/prof/<TAG>.{csv,tree.csv,meta.txt}: the per-PC
ledger with its stall classes, and the calling-context tree. A tree line is

  inclusive  self  calls  function        (calls a frame; + icache/dcache refill in it)

"(exception)" frames are interrupts, charged apart from what they interrupted; a
coroutine or thread that began before the window hangs under the root on its own.
"""
import argparse
import collections
import csv
import os
import re
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bench                                                    # noqa: E402

NM = 'C:/devkitPro/devkitARM/bin/arm-none-eabi-nm.exe'
OUT = f'{bench.LAB}/builds/bench/prof'


def symbols(elf, path):
    """address size name, functions only, the longest alias of an address; -> every name."""
    text = subprocess.run([NM, '-S', '--defined-only', elf], capture_output=True, text=True).stdout
    best = {}
    for line in text.splitlines():
        p = line.split()
        if len(p) == 4 and p[2] in 'tTwW':
            a, size = int(p[0], 16) & ~1, int(p[1], 16)
            if size and (a not in best or size > best[a][0]):
                best[a] = (size, p[3])
    with open(path, 'w', newline='\n') as f:
        for a in sorted(best):
            f.write(f'{a:x} {best[a][0]:x} {best[a][1]}\n')
    return {line.split()[-1] for line in text.splitlines()}


def run(args):
    os.makedirs(OUT, exist_ok=True)
    d = bench.build_dir(args.build)
    rom, elf = f'{d}/{bench.TARGET}.nds', f'{d}/{bench.TARGET}.elf'
    out = f'{OUT}/{args.tag}'
    names = symbols(elf, out + '.syms')
    for e in ('.csv', '.tree.csv', '.meta.txt', '.regions.csv'):
        if os.path.exists(out + e):
            os.remove(out + e)
    roster, stage = args.run.split(':')
    kinds, contents, two = bench.roster(roster)
    sets = [f'gNdsLabFourCpuGkind={stage}', f'gNdsLabFourCpuKinds={bench.word(kinds)}',
            f'gNdsLabP4Content={bench.word(contents)}', f'gNdsLabFourCpuTwo={two}'] + args.set
    if 'gNdsCpuProfileStart' in names:
        sets += [f'gNdsCpuProfileStart={args.start}', f'gNdsCpuProfileFrames={args.frames}']
    with bench.emulator_slot() as place:
        t0 = time.time()
        port = 4960 + 4 * place
        folder = bench.emulator(place, port, bench.PATCHED)
        bench.need_rom(rom)
        env = dict(os.environ, MELONDS_ARM9_PROFILE_CSV=out + '.csv', MELONDS_ARM9_PROFILE_SYMS=out + '.syms')
        e = subprocess.Popen([folder + 'melonDS.exe', rom], cwd=folder, startupinfo=bench.HIDE, env=env,
                             creationflags=subprocess.BELOW_NORMAL_PRIORITY_CLASS,
                             stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try:
            for _ in range(240):
                if bench.listening(port):
                    break
                time.sleep(0.5)
            with open(folder + 'prof.gdb', 'w') as f:
                f.write('\n'.join(['set pagination off', 'set confirm off', 'set remotetimeout 60',
                                   f'target remote 127.0.0.1:{port}', 'set remote X-packet off', 'tbreak main',
                                   'continue'] + [f'set variable {x}' for x in sets] + ['detach', 'quit']) + '\n')
            p = subprocess.run([bench.GDB, '-q', '-batch', '-x', folder + 'prof.gdb', elf], capture_output=True,
                               text=True, startupinfo=bench.HIDE, timeout=300)
            bad = [x for x in (p.stdout + p.stderr).splitlines() if 'No symbol' in x or 'rror' in x]
            if bad:
                sys.exit('\n'.join(bad))
            while not os.path.exists(out + '.meta.txt') and time.time() - t0 < args.timeout and e.poll() is None:
                time.sleep(1.0)
            time.sleep(1.0)
        finally:
            if e.poll() is None:
                e.kill()
            e.wait()
    if not os.path.exists(out + '.meta.txt'):
        sys.exit(f'{args.tag}: no profile in {args.timeout}s')
    with open(out + '.meta.txt', 'a') as f:
        f.write(f'frames={args.frames}\nrun={args.run}\nbuild={args.build}\nsets={" ".join(args.set)}\n')
    total, idle, _ = load(args.tag)[1:4]
    print(f'{args.tag}: {(total - idle):.0f} ticks of work a frame, {idle:.0f} idle [{time.time() - t0:.0f}s]')


class Node:
    __slots__ = ('name', 'parent', 'kids', 'calls', 'self', 'icache', 'dcache', 'incl', 'ii', 'di')


IDLE = {'armWaitForIrq', 'threadIrqWait', 'swiWaitForVBlank'}


def load(tag):
    path = f'{OUT}/{tag}'
    frames = int(re.search(r'^frames=(\d+)', open(path + '.meta.txt').read(), re.M).group(1))
    nodes = {}
    for r in csv.DictReader(open(path + '.tree.csv')):
        n = Node()
        n.name, n.parent, n.kids = r['function'], int(r['parent']), []
        n.calls = int(r['calls']) / frames
        n.self = int(r['cycles']) / 2 / frames
        n.icache, n.dcache = int(r['icache_fill']) / 2 / frames, int(r['dcache_fill']) / 2 / frames
        n.incl, n.ii, n.di = n.self, n.icache, n.dcache
        nodes[int(r['node'])] = n
    for i in sorted(nodes, reverse=True):
        n = nodes[i]
        if i != 0:
            p = nodes[n.parent]
            p.kids.append(n)
            # Waiting is nobody's work: it stops at the function that waits.
            if n.name not in IDLE:
                p.incl += n.incl
                p.ii += n.ii
                p.di += n.di
    idle = sum(n.self for n in nodes.values() if n.name in IDLE)
    return nodes, sum(n.self for n in nodes.values()), idle, frames


def line(n, depth):
    return (f'{n.incl:9.0f} {n.self:8.0f} {n.calls:8.1f}  {"  " * depth}{n.name}'
            + (f'   [i {n.ii:.0f} d {n.di:.0f}]' if n.incl >= 3000 else ''))


def show(n, depth, args):
    print(line(n, depth))
    if depth >= args.depth:
        return
    rest = 0.0
    for k in sorted(n.kids, key=lambda k: -k.incl):
        if k.name in IDLE:
            continue
        if k.incl >= args.min:
            show(k, depth + 1, args)
        else:
            rest += k.incl
    if rest >= args.min:
        print(f'{rest:9.0f} {"":8} {"":8}  {"  " * (depth + 1)}... smaller callees')


def tree(args):
    nodes, total, idle, _ = load(args.tag)
    print(f'{args.tag}: {total - idle:.0f} ticks of work a frame, {idle:.0f} idle\n'
          '     incl     self    calls  function')
    if not args.root:
        show(nodes[0], 0, args)
        return
    # Every place the function is entered from outside itself, merged.
    merged = merge([n for n in nodes.values() if n.name == args.root and not inside(nodes, n, args.root)])
    show(merged, 0, args)


def inside(nodes, n, name):
    while n is not nodes[0]:
        n = nodes[n.parent]
        if n.name == name:
            return True
    return False


def merge(group):
    m = Node()
    m.name, m.parent = group[0].name if group else '?', 0
    for a in ('calls', 'self', 'icache', 'dcache', 'incl', 'ii', 'di'):
        setattr(m, a, sum(getattr(n, a) for n in group))
    by = collections.defaultdict(list)
    for n in group:
        for k in n.kids:
            by[k.name].append(k)
    m.kids = [merge(v) for v in by.values()]
    return m


def flat(args):
    nodes, total, idle, _ = load(args.tag)
    f = collections.defaultdict(lambda: [0.0, 0.0, 0.0, 0.0, 0.0])
    without = set(args.without.split(',')) if args.without else set()
    # A parent comes before its children in the file, so one pass settles each node.
    kept = {}
    for i, n in nodes.items():
        up = kept.get(n.parent, not args.under) if i != 0 else not args.under
        kept[i] = n.name not in without and (up or n.name == args.under)
    shown = 0.0
    for i, n in nodes.items():
        if not kept[i]:
            continue
        shown += n.self if n.name not in IDLE else 0.0
        r = f[n.name]
        r[0] += n.self
        r[1] += n.calls
        r[2] += n.icache
        r[3] += n.dcache
        if not inside(nodes, n, n.name):
            r[4] += n.incl
    if args.under or without:
        print(f'{shown:.0f} ticks a frame' + (f' under {args.under}' if args.under else '')
              + (f' without {args.without}' if without else ''))
    print(f'{args.tag}: {total - idle:.0f} ticks of work a frame, {idle:.0f} idle\n'
          '     self     incl    calls   icache   dcache  function')
    rows = sorted(((k, v) for k, v in f.items() if k not in IDLE), key=lambda x: -x[1][4 if args.incl else 0])
    for k, v in rows[:args.top]:
        print(f'{v[0]:9.0f} {v[4]:8.0f} {v[1]:8.1f} {v[2]:8.0f} {v[3]:8.0f}  {k}')


def who(args):
    nodes, *_ = load(args.tag)
    callers = collections.defaultdict(lambda: [0.0, 0.0])
    group = [n for n in nodes.values() if n.name == args.function]
    for n in group:
        c = callers[nodes[n.parent].name]
        c[0] += n.incl
        c[1] += n.calls
    print('     incl    calls  called from')
    for k, v in sorted(callers.items(), key=lambda x: -x[1][0])[:args.top]:
        print(f'{v[0]:9.0f} {v[1]:8.1f}  {k}')
    print()
    args.depth = 1
    show(merge([n for n in group if not inside(nodes, n, args.function)]), 0, args)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    s = p.add_subparsers(dest='cmd', required=True)
    a = s.add_parser('run')
    a.add_argument('build')
    a.add_argument('tag')
    a.add_argument('run')
    a.add_argument('--start', type=int, default=400)
    a.add_argument('--frames', type=int, default=200)
    a.add_argument('--set', action='append', default=[])
    a.add_argument('--timeout', type=int, default=1500)
    a.set_defaults(f=run)
    a = s.add_parser('tree')
    a.add_argument('tag')
    a.add_argument('--root', default='')
    a.add_argument('--min', type=float, default=1500)
    a.add_argument('--depth', type=int, default=40)
    a.set_defaults(f=tree)
    a = s.add_parser('flat')
    a.add_argument('tag')
    a.add_argument('--top', type=int, default=60)
    a.add_argument('--incl', action='store_true', help='by inclusive cost')
    a.add_argument('--under', default='')
    a.add_argument('--without', default='')
    a.set_defaults(f=flat)
    a = s.add_parser('who')
    a.add_argument('tag')
    a.add_argument('function')
    a.add_argument('--top', type=int, default=20)
    a.add_argument('--min', type=float, default=100)
    a.set_defaults(f=who)
    args = p.parse_args()
    args.f(args)


if __name__ == '__main__':
    main()
