"""What deserves the DS's fast memories, by simulating the caches over recorded battles.

  python scripts/tools/fastmem_select.py record BUILD NAME ROSTER:STAGE START FRAMES
         [--set WORD=VALUE]... [--emulator EXE]
  python scripts/tools/fastmem_select.py code BUILD [--ship ELF] [--keep BYTES]
         --train NAME... [--check NAME...] [--leave SYMBOL...]
  python scripts/tools/fastmem_select.py data BUILD [--ship ELF] [--keep BYTES]
         --train NAME... [--check NAME...] [--leave SYMBOL...]
  python scripts/tools/fastmem_select.py lines BUILD [--choice JSON] --train NAME...
         [--check NAME...]

A four-player frame runs some 120 KB of main-RAM code through an 8 KB instruction cache
and reads its data through 4 KB. Every 32-byte line that code fetches costs ~40 ticks and
one of data ~18, together well over half of a heavy frame; nearly all are capacity misses,
so ordering functions or packing variables side by side gains little (both simulated
2026-12-22). What lies in ITCM or DTCM is never fetched, and leaves the caches to the rest;
and a function that begins on a line of its own takes half a line less each time it runs.

record  runs a match on the call-tree melonDS (calltree/README.md) with MELONDS_ARM9_RUNS
        and MELONDS_ARM9_DATA set: every straight run of code and every read of FRAMES
        frames from START, in builds/bench/runs/NAME.runs and .data. BUILD is a gate ROM
        with NDS_CPU_PROFILE=1. Twelve frames of a busy moment are enough; take eight or
        more rosters and stages. --emulator: a melonDS with the present patch, if the
        installed one (bench.PATCHED) is older than its recorders.
code    replays the recordings through the ARM946E-S's rules (4 ways, one round-robin
        counter a cache, filled by reads only) and swaps functions in and out of ITCM until
        nothing is won. A function takes its constants with it: they lie behind it and are
        read as data.
data    the same for variables and DTCM. Never for what the ARM7 or a DMA reads: neither
        reaches DTCM (--leave names what must stay out). Look at each newcomer.
lines   writes linker/nds_battle_lines.ld: every main-RAM function the --train recordings
        ran, on a cache line of its own (some 14 bytes of padding each) and in chains of
        those that follow one another. It leaves out what is in ITCM: with --choice, what
        will be there once code's choice-code.json is applied.

--check names recordings the choice does not see. With --ship, a newcomer must be in the
shipping ROM, code in the same size: some bodies are inlined into others only there. The
choice goes into linker/nds_hot_text.ld (code whose source has a section mark of its own
loses it), and into builds/bench/runs/choice-code.json or choice-data.json.

The chosen fill the memory up to --keep bytes (100; more where the shipping ROM's own
residents are larger). A replay is no measurement: compare the ROMs (bench.py).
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
READELF = 'C:/devkitPro/devkitARM/bin/arm-none-eabi-readelf.exe'
RUNS = f'{bench.LAB}/builds/bench/runs'
CODE_TICKS, DATA_TICKS = 40.0, 18.4             # a refill, by the emulator's books
ITCM, MAIN, DTCM, END = 0x01ff8000, 0x02000000, 0x02ff0000, 0x02ff4000
DTCM_ROOM = 0x3000                              # above it: the stacks (nds_hot_text.ld)
U16, U32 = ctypes.POINTER(ctypes.c_uint16), ctypes.POINTER(ctypes.c_uint32)
# Residents that are not there for speed, and leaves whose callers the replay cannot see.
STAY = re.compile(r'^(__arm|arm|__excpt|__aeabi|__ieee|irq|sf_|_arm|__[a-z]+sf|__udiv|__div|cpuGet|__wrap_cpu|'
                  r'threadI|sched|__irq_table|__sched_state|gNdsDtcmHotStack)')
# Instruments of the gate ROM, and linker stubs.
NEVER = re.compile(r'^(ndsRendererProfileSetOwner|ndsFreezeDiag|ndsTaskmanSample|ndsFxEffectCensus|ndsDiagnostics|'
                   r'tickGetCount|ndsPlatformTickHud|__\w+_from_arm|gNdsTickHud|gNdsFreezeDiag|gNdsLab|gNdsCpuProfile|'
                   r'gNds\w*(Count|Counts|Ticks|Calls|Misses|HighWater)$)')
# Words the tools poke before a run (their stub writes main memory), and what the ARM7 or a DMA reads.
POKED = re.compile(r'^(gNdsBattle(Pace|QueueReserve|ExactTicks)|gNdsQueueOff|gNdsFtrHoldMode|gNdsBattlePlayableFoxCpuEnabled|'
                   r'gSCManagerSceneData|gNds\w*(Start|Frames|Requested)$)')
SHARED = re.compile(r'Request|Prefetch|Landing|Mailbox|[Pp]xi|Ipc|Fifo|Packet(Words|s)?$|Palette|Oam|Affine|Sprite(Words|Shadow)')
CACHE = r'''
#include <stdint.h>
#include <string.h>
/* Straight runs of code, function f[i] from byte a[i] to b[i], functions at base[]. */
__declspec(dllexport) int64_t code(int64_t n, const uint16_t *f, const uint16_t *a,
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
/* Reads, each of object o[i] at address base[o[i]] + at[i]; 0: that object is not cached. */
__declspec(dllexport) int64_t data(int64_t n, const uint32_t *o, const uint32_t *at,
                                   const uint32_t *base, uint32_t *per)
{
    uint32_t tag[32][4]; unsigned next = 0; int64_t misses = 0;
    memset(tag, 0xff, sizeof(tag));
    for (int64_t i = 0; i < n; i++)
    {
        const uint32_t from = base[o[i]];
        if (from == 0u) { continue; }
        const uint32_t line = (from + at[i]) >> 5;
        uint32_t *s = tag[line & 31];
        if (s[0] == line || s[1] == line || s[2] == line || s[3] == line) { continue; }
        s[next++ & 3] = line; misses++;
        if (per) { per[o[i]]++; }
    }
    return misses;
}
'''


def sections(elf):
    """name -> (address, size)."""
    text = subprocess.run([READELF, '-S', '-W', elf], capture_output=True, text=True, check=True).stdout
    return {n: (int(a, 16), int(s, 16)) for n, a, s in
            re.findall(r'\]\s+(\S+)\s+\w+\s+([0-9a-f]{8})\s+[0-9a-f]+\s+([0-9a-f]+)', text)}


def placeable(elf):
    """The names the linker script can place by themselves: what has an input section of its own (-ffunction-sections,
    -fdata-sections), not a number the compiler gave (a local static's, a clone's)."""
    with open(elf[:-4] + '.map', encoding='utf-8', errors='replace') as f:
        names = set(re.findall(r'^ \.(?:text|data|bss)\.(\S+)', f.read(), re.M))
    return {n for n in names if not re.search(r'\.\d+$', n) or re.search(r'\.(constprop|part|isra)\.\d+$', n)}


def symbols(elf):
    """address -> (size, name, type), the longest alias of an address.

    Not the menus' overlays: in a battle their memory is heap."""
    heap = min((a for n, (a, _) in sections(elf).items() if n.startswith('.ovl.')), default=DTCM)
    text = subprocess.run([NM, '-S', '-n', elf], capture_output=True, text=True, check=True).stdout
    best = {}
    for line in text.splitlines():
        p = line.split()
        if len(p) == 4 and int(p[1], 16):
            a, size = int(p[0], 16), int(p[1], 16)
            if p[2] in 'tTwW':
                a &= ~1
            if (ITCM <= a < heap or DTCM <= a < END) and (a not in best or size > best[a][0]):
                best[a] = (size, p[3], p[2])
    return best


def record(args):
    import calltree
    os.makedirs(RUNS, exist_ok=True)
    out = f'{RUNS}/{args.name}'
    for e in ('.runs', '.data'):
        if os.path.exists(out + e):
            os.remove(out + e)
    os.environ['MELONDS_ARM9_RUNS'] = out + '.runs'
    os.environ['MELONDS_ARM9_DATA'] = out + '.data'
    if args.emulator:
        bench.PATCHED = args.emulator.replace('\\', '/')
    calltree.run(types.SimpleNamespace(
        build=args.build, tag=f'runs-{args.name}', run=args.run, start=args.start, frames=args.frames,
        timeout=900, set=['gNdsBattlePace=0', 'gNdsBattleExactTicks=1'] + args.set))
    if not os.path.exists(out + '.data'):
        sys.exit('nothing recorded: this melonDS has no MELONDS_ARM9_DATA (calltree/README.md)')
    with open(out + '.frames', 'w') as f:
        f.write(str(args.frames))
    print(args.name, os.path.getsize(out + '.runs') // 8, 'runs', os.path.getsize(out + '.data') // 4, 'reads')


class Replay:
    """The recordings, by object; every object's present place, and where a resident sent back would lie."""

    def __init__(self, dll, table, names):
        self.dll = dll
        at = np.array(sorted(table), dtype=np.int64)
        size = np.array([table[int(a)][0] for a in at], dtype=np.int64)
        code = np.array([table[int(a)][2] in 'tTwW' for a in at])
        self.frames, self.runs, self.reads = {}, {}, {}
        # The last object is everything without a name: heaps, stacks, WRAM. It never moves.
        self.count = len(at) + 1
        self.size = np.append(size, 1 << 30)
        self.name = [table[int(a)][1] for a in at] + ['(no name)']
        self.type = [table[int(a)][2] for a in at] + ['?']
        self.home = np.append(at, 0)
        for n in names:
            self.frames[n] = int(open(f'{RUNS}/{n}.frames').read())
            x = np.fromfile(f'{RUNS}/{n}.runs', dtype=np.uint32).reshape(-1, 2).astype(np.int64)
            k = np.searchsorted(at, x[:, 0], side='right') - 1
            ok = (k >= 0) & (x[:, 0] < at[k] + size[k]) & code[k]
            x, k = x[ok], k[ok]
            self.runs[n] = (k, x[:, 0] - at[k], np.minimum(x[:, 1] + 1, at[k] + size[k] - 1) - at[k])
            d = np.fromfile(f'{RUNS}/{n}.data', dtype=np.uint32).astype(np.int64)
            k = np.searchsorted(at, d, side='right') - 1
            ok = (k >= 0) & (d < at[k] + size[k])
            k = np.where(ok, k, self.count - 1)
            # (An unnamed read in the fast memories is a stack: nothing to fetch.)
            keep = ok | ((d >= MAIN) & ~((d >= DTCM) & (d < END)) & (d < 0x04000000))
            self.reads[n] = (k[keep].astype(np.uint32), (d - np.where(ok, at[k % len(at)], 0))[keep].astype(np.uint32))
        ran = np.zeros(self.count, bool)
        for k, _, _ in self.runs.values():
            ran[np.unique(k)] = True
        self.code_used = np.nonzero(ran)[0]
        self.data_used = np.unique(np.concatenate([np.unique(k) for k, _ in self.reads.values()])).astype(np.int64)
        fast = (self.home < MAIN) | ((self.home >= DTCM) & (self.home < END))
        fast[-1] = False
        self.fast = fast
        back, p = self.home.copy(), 0x02300000
        for i in np.nonzero(fast)[0]:
            p = (p + 3) & ~3
            back[i] = p
            p += int(self.size[i])
        self.back = back
        # The code simulation counts objects in 16 bits: only those that ran.
        self.short = np.zeros(self.count, dtype=np.int64)
        self.short[self.code_used] = np.arange(len(self.code_used))
        self.runs16 = {n: (self.short[k].astype(np.uint16), a.astype(np.uint16), b.astype(np.uint16))
                       for n, (k, a, b) in self.runs.items()}

    def ticks(self, names, inside, want=None, code=True):
        """Ticks of refills over `names`; `want` gets each object's own."""
        t = 0.0
        if code:
            base = self.back[self.code_used].astype(np.uint32)
            for n in names:
                f, a, b = self.runs16[n]
                m = ~inside[self.code_used][f]
                f, a, b = f[m].copy(), a[m].copy(), b[m].copy()
                per = np.zeros(65536, dtype=np.uint32)
                c = self.dll.code(len(f), f.ctypes.data_as(U16), a.ctypes.data_as(U16), b.ctypes.data_as(U16),
                                  base.ctypes.data_as(U32), per.ctypes.data_as(U32) if want is not None else None)
                t += c * CODE_TICKS
                if want is not None:
                    want[self.code_used] += per[:len(self.code_used)] * CODE_TICKS
        base = np.where(inside, 0, self.back).astype(np.uint32)
        base[-1] = 0x20                         # (the unnamed keep their own address)
        for n in names:
            o, at = self.reads[n]
            per = np.zeros(self.count, dtype=np.uint32)
            c = self.dll.data(len(o), o.ctypes.data_as(U32), at.ctypes.data_as(U32), base.ctypes.data_as(U32),
                              per.ctypes.data_as(U32) if want is not None else None)
            t += c * DATA_TICKS
            if want is not None:
                want += per * DATA_TICKS
        return t


def choose(args):
    elf = f'{bench.build_dir(args.build)}/{bench.TARGET}.elf'
    table = symbols(elf)
    data = args.what == 'data'
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as d:
        with open(f'{d}/cache.c', 'w') as f:
            f.write(CACHE)
        subprocess.run(['gcc', '-O3', '-shared', '-o', f'{d}/cache.dll', f'{d}/cache.c'], check=True)
        dll = ctypes.CDLL(f'{d}/cache.dll')
        dll.code.restype = dll.data.restype = ctypes.c_int64
        dll.code.argtypes = [ctypes.c_int64, U16, U16, U16, U32, U32]
        dll.data.argtypes = [ctypes.c_int64, U32, U32, U32, U32]
        r = Replay(dll, table, list(dict.fromkeys(args.train + args.check)))
        if args.what == 'lines':
            lines(args, r, placeable(elf))
        else:
            select(args, r, data, sections(elf), placeable(elf))
        ctypes.windll.kernel32.FreeLibrary(ctypes.c_void_p(dll._handle))


def select(args, r, data, sizes, named):
    kinds = 'bBdD' if data else 'tTwW'
    used = r.data_used if data else r.code_used
    low, high = (DTCM, END) if data else (ITCM, MAIN)
    room = (r.size + 3) & ~3
    mine = np.array([t in kinds for t in r.type])
    seen = np.zeros(r.count, bool)
    seen[used] = True
    resident = mine & (r.home >= low) & (r.home < high)
    stays = np.array([STAY.match(n) is not None for n in r.name]) & resident
    # What no recording touches gives its place up: a word a battle does not read, a kernel of another stage.
    unused = resident & ~seen & ~stays & np.array([n in named for n in r.name])
    unseen = [(int(r.size[i]), r.name[i]) for i in np.nonzero(resident & ~seen & ~unused)[0]]
    ship = None
    if args.ship:
        ship = {n: s for s, n, _ in symbols(args.ship).values()}
    may = mine & seen & ~resident & (r.size <= (256 if data else 6000)) & (r.home < 0x02400000)
    for i in np.nonzero(may)[0]:
        n = r.name[i]
        if n not in named or NEVER.match(n) or n in args.leave or (
                data and (POKED.match(n) or (int(r.size[i]) > 4 and SHARED.search(n)))) or (ship is not None and (
                n not in ship or (not data and ship[n] > int(r.size[i]) + 16))):
            may[i] = False
    # What the other fast memory holds stays there.
    inside = r.fast & ~unused
    ft = sum(r.frames[n] for n in args.train)
    fc = max(1, sum(r.frames[n] for n in args.check))

    def cost(names, state, want=None):
        return r.ticks(names, state, want, code=not data)

    def show(state):
        return (f'{cost(args.train, state) / ft / 1000:.1f}K ticks a frame'
                + (f', unseen {cost(args.check, state) / fc / 1000:.1f}K' if args.check else ''))

    taken, idle = int(room[(resident & seen) | unused].sum()), int(room[resident & ~seen & ~unused].sum())
    whole = DTCM_ROOM if data else MAIN - ITCM
    used_up = (sizes['.dtcm.bss'][0] + sizes['.dtcm.bss'][1] - DTCM if data else
               sizes['.itcm'][0] + sizes['.itcm'][1] - ITCM)
    # What no symbol names (alignment, vectors, tables) stays.
    args.room = whole - (used_up - taken - idle) - idle - args.keep
    print(f'{used_up} of {whole} B used; {idle} B stay unused '
          f'({", ".join(f"{n} {s}" for s, n in sorted(unseen, reverse=True)[:8])}), {int(room[unused].sum())} B unused leave; '
          f'the chosen may take {args.room} B')
    print(f'refills now: {show(inside)}')
    def rank(inside):
        """The state's ticks; the residents by what a byte of them saves, the others by what a byte of them costs."""
        own = np.zeros(r.count)
        before = cost(args.train, inside, own)
        worth = {}
        for i in np.nonzero(inside & resident_or(may, resident) & seen & ~stays)[0]:
            without = inside.copy()
            without[i] = False
            worth[i] = (cost(args.train, without) - before) / room[i]
        enter = sorted((i for i in np.nonzero(~inside & (may | (resident & seen)))[0] if own[i] > 0),
                       key=lambda i: -own[i] / room[i])
        return before, own, worth, sorted(worth, key=worth.get), enter

    def left(state):
        return args.room - int(room[state & mine & seen & in_reach(r, low, high, may)].sum())

    step, few = 0, 60
    while few > 5 and step < 24:
        before, own, worth, leave, enter = rank(inside)
        trial, free, moved, gone = inside.copy(), left(inside), 0, 0
        for i in enter[:few]:
            while free < room[i] and gone < len(leave) and worth[leave[gone]] < own[i] / room[i] * 0.9:
                trial[leave[gone]] = False
                free += int(room[leave[gone]])
                gone += 1
            if free >= room[i]:
                trial[i] = True
                free -= int(room[i])
                moved += 1
        after = cost(args.train, trial)
        print(f'  round {step}: {moved} in, {gone} out: {show(trial)}', flush=True)
        step += 1
        if after >= before * 0.9997:
            # Too many at once, each judged as if it came alone: fewer.
            few //= 2
            continue
        inside = trial
    # Then one at a time, each tried for real.
    for turn in range(3):
        before, own, worth, leave, enter = rank(inside)
        start, won = before, 0
        for i in enter[:150]:
            trial, free = inside.copy(), left(inside)
            for k in leave:
                if free >= room[i]:
                    break
                if trial[k] and k != i:
                    trial[k] = False
                    free += int(room[k])
            if free < room[i]:
                continue
            trial[i] = True
            after = cost(args.train, trial)
            if after < before - 20 * ft:
                inside, before, won = trial, after, won + 1
        print(f'  one by one: {won} swaps: {show(inside)}', flush=True)
        if start - before < 300 * ft:
            break
    into = np.nonzero(inside & ~r.fast)[0]
    out = np.nonzero(r.fast & ~inside)[0]
    print(f'IN  ({int(room[into].sum())} B) ' + ', '.join(f'{r.name[i]} ({r.size[i]}{"" if not data else r.type[i]})' for i in into))
    print(f'OUT ({int(room[out].sum())} B) ' + ', '.join(f'{r.name[i]} ({r.size[i]})' for i in out))
    with open(f'{RUNS}/choice-{args.what}.json', 'w') as f:
        json.dump({'in': [[r.name[i], int(r.size[i]), r.type[i]] for i in into],
                   'out': [[r.name[i], int(r.size[i]), r.type[i]] for i in out], 'unseen': unseen}, f, indent=1)


def chains(r, names):
    """The functions of `names` that run in main RAM, those that follow one another in time side by side."""
    first, edges = {}, {}
    for n in names:
        k = r.runs[n][0]
        k = k[~r.fast[k]]
        m = max(1, len(k) // r.frames[n])
        for i in range(0, len(k), m):
            u, at = np.unique(k[i:i + m], return_index=True)
            for f, g in zip(u.tolist(), at.tolist()):
                first.setdefault(f, []).append(g / m)
        hop = k[1:] != k[:-1]
        pair, times = np.unique(np.minimum(k[1:], k[:-1])[hop] * r.count + np.maximum(k[1:], k[:-1])[hop],
                                return_counts=True)
        for p, c in zip(pair.tolist(), times.tolist()):
            # More than some trips a frame find each other in the cache anyway.
            edges[p] = edges.get(p, 0) + min(c / r.frames[n], 6)
    place = {f: float(np.median(v)) for f, v in first.items()}
    chain, home = {f: [f] for f in place}, {f: f for f in place}
    for p in sorted(edges, key=lambda p: -edges[p]):
        s, e = divmod(p, r.count)
        a, b = home[s], home[e]
        if a == b or sum(int(r.size[f]) for f in chain[a] + chain[b]) > 8192:
            continue
        x, y = chain[a], chain.pop(b)
        # Joined where the two lie nearest their chains' ends.
        if x.index(s) < len(x) / 2:
            x = x[::-1]
        if y.index(e) >= len(y) / 2:
            y = y[::-1]
        chain[a] = x + y
        for f in y:
            home[f] = a
    return [f for c in sorted(chain.values(), key=lambda c: min(place[f] for f in c)) for f in c]


def lines(args, r, named):
    if args.choice:
        with open(args.choice) as f:
            choice = json.load(f)
        for what, there in (('in', True), ('out', False)):
            names = {n for n, _, _ in choice[what]}
            named |= names                      # (without the mark that keeps some there now)
            r.fast[[i for i in range(r.count) if r.name[i] in names and r.type[i] in 'tTwW']] = there
    order = [f for f in chains(r, args.train) if r.name[f] in named and not NEVER.match(r.name[f])]

    def show(what):
        print(f'{what}: {r.ticks(args.train, r.fast) / sum(r.frames[n] for n in args.train) / 1000:.1f}K ticks a frame'
              + (f', unseen {r.ticks(args.check, r.fast) / sum(r.frames[n] for n in args.check) / 1000:.1f}K'
                 if args.check else ''))

    keep = ~r.fast & (r.home >= MAIN)
    r.back[keep] = r.home[keep]
    show('refills now')
    # (Where the list lies does not matter, only that nothing else lies there.)
    p = 0x02400000
    for f in order:
        p = (p + 31) & ~31
        r.back[f] = p
        p += int(r.size[f])
    show('on lines of their own')
    path = f'{bench.LAB}/linker/nds_battle_lines.ld'
    with open(path, 'w', newline='\n') as f:
        f.write('/* The main-RAM functions a battle runs, each on a cache line of its own start and in chains of\n'
                ' * those that follow one another. Generated: scripts/tools/fastmem_select.py lines. */\n')
        for i in order:
            name = re.sub(r'\.(constprop|part|isra)\.\d+$', r'.\1.*', r.name[i])
            f.write(f'. = ALIGN(32); *(.text.{name})\n')
    print(f'{len(order)} functions, {int(r.size[order].sum())} B and {p - 0x02400000 - int(r.size[order].sum())} B of padding, in {path}')


def resident_or(may, resident):
    return may | resident


def in_reach(r, low, high, may):
    return may | ((r.home >= low) & (r.home < high))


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
    for what in ('code', 'data', 'lines'):
        a = c.add_parser(what)
        a.add_argument('build')
        a.add_argument('--keep', type=int, default=100)
        a.add_argument('--ship', default='')
        a.add_argument('--train', nargs='+', required=True)
        a.add_argument('--check', nargs='+', default=[])
        a.add_argument('--leave', nargs='+', default=[])
        a.add_argument('--choice', default='')
    args = p.parse_args()
    (record if args.what == 'record' else choose)(args)


if __name__ == '__main__':
    main()
