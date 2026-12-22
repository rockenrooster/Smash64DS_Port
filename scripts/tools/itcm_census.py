"""What each function's instruction-cache refills cost, or would cost, from main
RAM: which ITCM residents have stopped paying, and what would pay in their place.

  python scripts/tools/itcm_census.py ELF TAG[,TAG...] [--top 45]

ELF is the profiling ROM's, TAG a calltree.py run of it (builds/bench/prof); give
several (a one-on-one, four players, a busy window), their mean is what counts.
A function in main RAM is priced at its measured refill, the cycle each
instruction takes anyway left out. A resident has none to
measure: it is priced at the cache lines a call of it touches, times its calls,
times a line's 23 ticks, less the share that stays cached between calls -- which
main-RAM functions called as often show (the first line printed).

Read the ticks a byte: ITCM is full, so a swap pays when what comes in is well
above what goes out. The shipping ROM's sizes are the ones that must fit
(build_play_rom.ps1 links it); a gate ROM evicts common.ps1's $S64SweepEvictions.
"""
import argparse
import bisect
import collections
import csv
import math
import os
import re
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bench                                                    # noqa: E402

NM = 'C:/devkitPro/devkitARM/bin/arm-none-eabi-nm.exe'
OUT = f'{bench.LAB}/builds/bench/prof'
LINE, LINE_TICKS = 32, 23.0
ITCM, MAIN = range(0x01ff8000, 0x02000000), range(0x02000000, 0x02400000)


def functions(elf):
    """{address: (size, name)}, the longest name at an address."""
    best = {}
    for l in subprocess.run([NM, '-S', '--defined-only', elf], capture_output=True, text=True).stdout.splitlines():
        p = l.split()
        if len(p) == 4 and p[2] in 'tTwW' and int(p[1], 16):
            at, size = int(p[0], 16) & ~1, int(p[1], 16)
            if at not in best or size > best[at][0]:
                best[at] = (size, p[3])
    return best


def rows(path):
    with open(path) as f:
        yield from csv.DictReader(f)


def measure(tag, best):
    """{name: [refill if every call began cold, refill measured, calls]} a frame."""
    starts = sorted(best)
    frames = int(re.search(r'^frames=(\d+)', open(f'{OUT}/{tag}.meta.txt').read(), re.M).group(1))
    calls = collections.Counter()
    for r in rows(f'{OUT}/{tag}.tree.csv'):
        calls[r['function']] += int(r['calls'])
    ran, fill = {}, collections.Counter()
    for r in rows(f'{OUT}/{tag}.csv'):
        pc = int(r['pc'], 16)
        i = bisect.bisect_right(starts, pc) - 1
        if i < 0 or pc >= starts[i] + best[starts[i]][0]:
            continue
        name = best[starts[i]][1]
        key = (name, pc // LINE)
        ran[key] = max(ran.get(key, 0), int(r['instructions']))
        # The column also holds the one cycle any instruction from main RAM takes.
        fill[name] += max(0, int(r['icache_fill']) - int(r['instructions']))
    lines = collections.Counter()
    for (name, _), n in ran.items():
        lines[name] += min(1.0, n / max(1, calls[name]))
    return {n: [lines[n] * calls[n] * LINE_TICKS / frames, fill[n] / 2 / frames, calls[n] / frames] for n in fill}


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('elf')
    p.add_argument('tags')
    p.add_argument('--top', type=int, default=45)
    a = p.parse_args()
    best, tags = functions(a.elf), a.tags.split(',')
    total = collections.defaultdict(lambda: [0.0, 0.0, 0.0])
    for tag in tags:
        for name, v in measure(tag, best).items():
            for i in range(3):
                total[name][i] += v[i] / len(tags)
    where = {name: (at, size) for at, (size, name) in best.items()}
    group = lambda calls: min(6, int(math.log2(max(1.0, calls))))
    seen = collections.defaultdict(lambda: [0.0, 0.0])
    for name, (cold, fill, calls) in total.items():
        if where[name][0] in MAIN and calls >= 0.5:
            seen[group(calls)][0] += fill
            seen[group(calls)][1] += cold
    share = {k: f / c for k, (f, c) in seen.items() if c}
    print('refill measured / were every call cold, by calls a frame:',
          ', '.join(f'{2 ** k}+ {v:.2f}' for k, v in sorted(share.items())))
    table = []
    for name, (cold, fill, calls) in total.items():
        at, size = where[name]
        if at in ITCM:
            table.append((cold * share.get(group(calls), 0.5) / size, cold * share.get(group(calls), 0.5), calls, size, name, True))
        elif at in MAIN:
            table.append((fill / size, fill, calls, size, name, False))
    table.sort()
    for title, part in (('ITCM residents, least refill saved a byte first', [r for r in table if r[5]][:a.top]),
                        ('main RAM, most refill a byte first', [r for r in table[::-1] if not r[5] and r[1] >= 120][:a.top])):
        print(f'\n{title}\n  /byte   ticks    calls   size  function')
        for per, ticks, calls, size, name, _ in part:
            print(f'{per:7.2f} {ticks:7.0f} {calls:8.1f} {size:6d}  {name}')


if __name__ == '__main__':
    main()
