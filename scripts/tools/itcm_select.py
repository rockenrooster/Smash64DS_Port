"""Which main-RAM functions deserve the 32 KB of ITCM, by simulating the instruction cache.

  python scripts/tools/itcm_select.py record BUILD NAME ROSTER:STAGE START FRAMES
         [--set WORD=VALUE]... [--emulator EXE]
  python scripts/tools/itcm_select.py choose BUILD --room BYTES [--ship ELF]
         --train NAME... --check NAME...

A battle frame runs some 120 KB of main-RAM code through an 8 KB cache, and every
32-byte line it fetches costs ~35 ticks; 95 % of the refills are capacity misses, so
neither ordering functions nor locking cache ways gains anything (both simulated
2026-12-22). What is in ITCM is never fetched, and leaves the cache to the rest.

record  runs a match on the call-tree melonDS (calltree/README.md) with
        MELONDS_ARM9_RUNS set: every straight run of code of FRAMES frames from START,
        8 bytes each, in builds/bench/runs/NAME.runs. BUILD is a gate ROM with
        NDS_CPU_PROFILE=1. Twelve frames of a busy moment are enough; take eight or
        more rosters and stages. --emulator: a melonDS with the present patch, if
        the installed one (bench.PATCHED) is older than its recorder.
choose  replays the recordings through the ARM946E-S's rules (4 ways, 64 sets, one
        round-robin counter for all of them) and swaps functions in and out of ITCM
        until nothing is won: a candidate enters by its refills a byte, a resident
        leaves by the refills its absence was simulated to cost. --check names
        recordings the choice does not see. With --ship, a candidate must have the
        shipping ROM's size too: some bodies are inlined into others only there.
        Prints what to move in and out (linker/nds_hot_text.ld, and the sources' own
        section marks) and leaves it in builds/bench/runs/choice.json.

BYTES is what the chosen functions may take together: ITCM's 32,736 less what stays
there unseen (the .itcm section's size less the residents' sizes, printed first) and
some 100 for alignment. Replays say nothing of data; measure the ROM (bench.py).
"""
import argparse
import ctypes
import json
import os
import re
import subprocess
import sys
import tempfile
import types

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bench                                                    # noqa: E402

NM = 'C:/devkitPro/devkitARM/bin/arm-none-eabi-nm.exe'
RUNS = f'{bench.LAB}/builds/bench/runs'
WORDS16 = ctypes.POINTER(ctypes.c_uint16)
WORDS32 = ctypes.POINTER(ctypes.c_uint32)
# Residents that are not there for speed, and leaves whose callers the replay cannot see.
STAY = re.compile(r'^(__arm|arm|__excpt|__aeabi|__ieee|irq|sf_|_arm|__[a-z]+sf|__udiv|__div|cpuGet|__wrap_cpu|'
                  r'threadI|sched)')
# Instruments of the gate ROM, and linker stubs.
NEVER = re.compile(r'^(ndsRendererProfileSetOwner|ndsFreezeDiag|ndsTaskmanSample|ndsFxEffectCensus|ndsDiagnostics|'
                   r'tickGetCount|ndsPlatformTickHud|__\w+_from_arm)')
CACHE = r'''
#include <stdint.h>
#include <string.h>
__declspec(dllexport) int64_t cost(int64_t n, const uint16_t *f, const uint16_t *a,
                                   const uint16_t *b, const uint32_t *base, uint32_t *per)
{
    uint32_t tag[64][4]; unsigned next = 0; int64_t misses = 0;
    memset(tag, 0xff, sizeof(tag));
    for (int64_t i = 0; i < n; i++)
    {
        const uint32_t last = (base[f[i]] + b[i]) >> 5;
        for (uint32_t line = (base[f[i]] + a[i]) >> 5; line <= last; line++)
        {
            uint32_t *s = tag[line & 63];
            if (s[0] == line || s[1] == line || s[2] == line || s[3] == line) { continue; }
            s[next++ & 3] = line; misses++;
            if (per) { per[f[i]]++; }
        }
    }
    return misses;
}
'''


def functions(elf):
    """Addresses, sizes and names of the functions, the longest alias of an address."""
    text = subprocess.run([NM, '-S', '-n', elf], capture_output=True, text=True, check=True).stdout
    best = {}
    for line in text.splitlines():
        p = line.split()
        if len(p) == 4 and p[2] in 'tTwW':
            a, size = int(p[0], 16) & ~1, int(p[1], 16)
            if size and 0x01ff8000 <= a < 0x02400000 and (a not in best or size > best[a][0]):
                best[a] = (size, p[3])
    at = sorted(best)
    return (np.array(at, dtype=np.int64), np.array([best[a][0] for a in at], dtype=np.int64),
            [best[a][1] for a in at])


def record(args):
    import calltree
    os.makedirs(RUNS, exist_ok=True)
    out = f'{RUNS}/{args.name}.runs'
    if os.path.exists(out):
        os.remove(out)
    os.environ['MELONDS_ARM9_RUNS'] = out
    if args.emulator:
        bench.PATCHED = args.emulator.replace('\\', '/')
    calltree.run(types.SimpleNamespace(
        build=args.build, tag=f'runs-{args.name}', run=args.run, start=args.start, frames=args.frames,
        timeout=600, set=['gNdsBattlePace=0', 'gNdsBattleExactTicks=1'] + args.set))
    if not os.path.exists(out):
        sys.exit('nothing recorded: this melonDS has no MELONDS_ARM9_RUNS (calltree/README.md)')
    with open(out[:-5] + '.frames', 'w') as f:
        f.write(str(args.frames))
    print(args.name, os.path.getsize(out) // 8, 'runs')


def choose(args):
    elf = f'{bench.build_dir(args.build)}/{bench.TARGET}.elf'
    addr, size, name = functions(elf)
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as d:
        with open(f'{d}/cache.c', 'w') as f:
            f.write(CACHE)
        subprocess.run(['gcc', '-O3', '-shared', '-o', f'{d}/cache.dll', f'{d}/cache.c'], check=True)
        dll = ctypes.CDLL(f'{d}/cache.dll')
        dll.cost.restype = ctypes.c_int64
        dll.cost.argtypes = [ctypes.c_int64, WORDS16, WORDS16, WORDS16, WORDS32, WORDS32]
        select(args, dll, addr, size, name)
        ctypes.windll.kernel32.FreeLibrary(ctypes.c_void_p(dll._handle))


def select(args, dll, addr, size, name):
    raw, frames = {}, {}
    for o in args.train + args.check:
        x = np.fromfile(f'{RUNS}/{o}.runs', dtype=np.uint32).reshape(-1, 2).astype(np.int64)
        k = np.searchsorted(addr, x[:, 0], side='right') - 1
        ok = (k >= 0) & (x[:, 0] < addr[k] + size[k])
        x, k = x[ok], k[ok]
        raw[o] = (k, x[:, 0] - addr[k], np.minimum(x[:, 1] + 1, addr[k] + size[k] - 1) - addr[k])
        frames[o] = int(open(f'{RUNS}/{o}.frames').read())
    used = np.unique(np.concatenate([v[0] for v in raw.values()]))
    n, sz, nm = len(used), size[used], [name[i] for i in used]
    now = addr[used] < 0x02000000
    # A resident sent back lies in main RAM behind everything else, side by side.
    base, p = np.zeros(65536, dtype=np.uint32), 0x02300000
    base[:n] = np.where(now, 0, addr[used])
    for i in np.nonzero(now)[0]:
        p = (p + 3) & ~3
        base[i] = p
        p += int(sz[i])
    runs = {o: (np.searchsorted(used, k).astype(np.uint16), a.astype(np.uint16), b.astype(np.uint16))
            for o, (k, a, b) in raw.items()}

    def total(names, inside, per=None):
        c = 0
        for o in names:
            f, a, b = runs[o]
            m = ~inside[f]
            f, a, b = f[m].copy(), a[m].copy(), b[m].copy()
            q = np.zeros(65536, dtype=np.uint32) if per is not None else None
            c += dll.cost(len(f), f.ctypes.data_as(WORDS16), a.ctypes.data_as(WORDS16), b.ctypes.data_as(WORDS16),
                          base.ctypes.data_as(WORDS32), q.ctypes.data_as(WORDS32) if q is not None else None)
            if per is not None:
                per += q[:n]
        return c

    ft = sum(frames[o] for o in args.train)
    fc = max(1, sum(frames[o] for o in args.check))
    ship = None
    if args.ship:
        _, s, m = functions(args.ship)
        ship = dict(zip(m, (int(v) for v in s)))
    allowed = np.array([NEVER.match(x) is None and (ship is None or ship.get(x, 1 << 30) <= int(s) + 16)
                        for x, s in zip(nm, sz)])
    stays = np.array([STAY.match(x) is not None for x in nm]) & now
    state = now.copy()
    print(f'{n} functions ran; ITCM holds {int(sz[state].sum())} B of them; refills a frame: '
          f'{total(args.train, state) // ft}, unseen {total(args.check, state) // fc}, '
          f'with nothing in ITCM {total(args.train, np.zeros(n, bool)) // ft}')
    for step in range(12):
        own = np.zeros(n, dtype=np.int64)
        before = total(args.train, state, own)
        worth = {}
        for i in np.nonzero(state & ~stays)[0]:
            without = state.copy()
            without[i] = False
            worth[i] = (total(args.train, without) - before) / sz[i]
        leave = sorted(worth, key=worth.get)
        enter = sorted((i for i in np.nonzero(~state & allowed)[0] if sz[i] < 6000), key=lambda i: -own[i] / sz[i])
        trial, free, moved, gone = state.copy(), args.room - int(sz[state].sum()), 0, 0
        for i in enter[:60]:
            while free < sz[i] and gone < len(leave) and worth[leave[gone]] < own[i] / sz[i] * 0.9:
                trial[leave[gone]] = False
                free += int(sz[leave[gone]])
                gone += 1
            if free >= sz[i]:
                trial[i] = True
                free -= int(sz[i])
                moved += 1
        after = total(args.train, trial)
        print(f'  round {step}: {moved} in, {gone} out: {after // ft} refills a frame, unseen '
              f'{total(args.check, trial) // fc}; {int(sz[trial].sum())} B', flush=True)
        if after >= before * 0.9995:
            break
        state = trial
    into = [i for i in np.nonzero(state & ~now)[0]]
    out = [i for i in np.nonzero(now & ~state)[0]]
    print('IN  ' + ', '.join(f'{nm[i]} ({sz[i]})' for i in into))
    print('OUT ' + ', '.join(f'{nm[i]} ({sz[i]})' for i in out))
    with open(f'{RUNS}/choice.json', 'w') as f:
        json.dump({'in': [nm[i] for i in into], 'out': [nm[i] for i in out]}, f)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    c = p.add_subparsers(dest='what', required=True)
    a = c.add_parser('record')
    a.add_argument('build')
    a.add_argument('name')
    a.add_argument('run')
    a.add_argument('start', type=int)
    a.add_argument('frames', type=int)
    a.add_argument('--set', action='append', default=[])
    a.add_argument('--emulator', default='')
    a = c.add_parser('choose')
    a.add_argument('build')
    a.add_argument('--room', type=int, required=True)
    a.add_argument('--ship', default='')
    a.add_argument('--train', nargs='+', required=True)
    a.add_argument('--check', nargs='+', default=[])
    args = p.parse_args()
    (record if args.what == 'record' else choose)(args)


if __name__ == '__main__':
    main()
