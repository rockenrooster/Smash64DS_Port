"""One long match on a gate ROM, as a player has it: automatic pacing, every item, four computer players.

  python scripts/tools/longtest/soak.py BUILD RUN MINUTES [--tag TAG] [--set NAME=VALUE]... [--late FILE]

BUILD   a gate ROM (build_gate_rom.ps1): a folder's path or a name under builds/.
RUN     ROSTER:STAGE as bench.py has it, e.g. mixE:1 (Ike, Palutena, Fox, Mario on Sector Z).
--late  a file for every late picture: its number and how many refreshes it took.

One line at the end: pictures, how many of them took longer than a refresh, the lowest free heap, whether the match came
to its Results. Exit code 1 for a fault, a list that was not drawn, or a match without an end.
"""
import argparse
import os
import sys

import watching
from watching import bench

RESULTS = 24                    # nSCKindVSResults
BUCKET = 'gNdsBattlePlayablePacingPresentIntervalBucket'


def listed(program, run, minutes, sets):
    kinds, contents, two = bench.roster(run[0])
    words = {'gNdsLabFourCpuGkind': int(run[1]), 'gNdsLabFourCpuKinds': bench.word(kinds),
             'gNdsLabP4Content': bench.word(contents), 'gNdsLabFourCpuTwo': two,
             'gNdsBattlePace': 0, 'gNdsBattleExactTicks': 1, 'gNdsLabItemRate': 5, **sets}
    w = watching.Watch(program)
    w.trap('main', 'main', poke=words)
    # the length as the battle's first tick finds it
    w.trap('begin', 'scVSBattleStartBattle', poke={'gSCManagerBattleState->time_limit': minutes})
    pictures = {'picture': 'gNdsBattlePlayablePacingPresentedFrames'}
    w.faults(pictures)
    w.trap('undrawn', 'ndsRendererRecordNativeFailure', pictures, regs=True)
    for label, expression in {**pictures, 'on': f'{BUCKET}[1]', 'two': f'{BUCKET}[2]', 'three': f'{BUCKET}[3]',
                              'four': f'{BUCKET}[4]', 'more': f'{BUCKET}[5]', 'low': 'gNdsTaskmanGeneralHeapFreeMin',
                              'top': 'gSYTaskmanGeneralHeap.end', 'used': 'gSYTaskmanGeneralHeap.ptr'}.items():
        w.add('tell', expression, label)
    for i, label in ((2, 'took2'), (3, 'took3'), (4, 'took4'), (5, 'took5')):
        w.add('watch', f'{BUCKET}[{i}]', label)
    w.line('every e10')
    w.line('bytes')
    w.add('end', 'gSCManagerSceneData.scene_curr', RESULTS)
    w.line(f'limit {(minutes + 5) * 3600:x}')
    return w.text()


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('build')
    p.add_argument('run')
    p.add_argument('minutes', type=int)
    p.add_argument('--tag', default='soak')
    p.add_argument('--set', action='append', default=[])
    p.add_argument('--late', default='')
    p.add_argument('--out', default=watching.OUT)
    a = p.parse_args()
    rom, elf = watching.rom_of(a.build)
    program = watching.Program(elf)
    sets = {k: int(v, 0) for k, v in (x.split('=') for x in a.set)}
    log = f"{a.out}/{a.tag}-{a.run.replace('/', '_').replace(':', '-g')}.log"
    ev, took, over = watching.play(rom, listed(program, a.run.split(':'), a.minutes, sets), log, a.minutes * 200 + 600)
    # (a number read in the middle of a cache line's refill is none: no match has more pictures than refreshes)
    ev = [e for e in ev if e.at.get('picture', 0) <= e.frame]
    minutes = [e for e in ev if e.what == 'every' and e.at['picture']]
    late = [e for e in ev if e.what.startswith('took') and e.value and e.at['picture']]
    if a.late:
        with open(a.late, 'w') as f:
            f.writelines(f"{e.at['picture']} {e.what[4:]}\n" for e in late)
    bad = [f"{e.what} at picture {e.at['picture']}: {e.where(program)}" for e in ev if e.what in ('fault', 'memory', 'sound')]
    bad += [f"undrawn list at picture {e.at['picture']}: owner {e.at['r0']}, list {e.at['r1']:x}, reason {e.at['r2']}"
            for e in ev if e.what == 'undrawn']
    bad += [f"byte written to {e.at['addr']:x} by {program.name(e.at['pc'] - 8)}" for e in ev if e.what == 'bytes']
    faults = any(e.what in ('fault', 'memory', 'sound') for e in ev)
    at_end = over and ev[-1].frame < (a.minutes + 5) * 3600 and not faults
    if not at_end:
        bad.append('no Results')
    last = max((e for e in ev if e.at.get('picture')), key=lambda e: e.at['picture'], default=None)
    if last is None:
        sys.exit(f'{a.run}: no picture of a match, {bad}')
    slow = sum(last.at[k] for k in ('two', 'three', 'four', 'more'))
    free = [(e.at['top'] - e.at['used']) // 1024 for e in minutes]
    print(f"{a.run}: {last.at['picture']} pictures in {ev[-1].frame / 3600:.1f} minutes of the console ({took:.0f} s), "
          f"{slow} longer than a refresh ({100 - 100 * slow / last.at['picture']:.2f}% on time), "
          f"lowest heap {min(e.at['low'] for e in minutes)}, free each minute {min(free)} to {max(free)} KB, "
          f"bad: {' | '.join(list(dict.fromkeys(bad))[:6]) or 'none'}", flush=True)
    sys.exit(1 if bad else 0)


if __name__ == '__main__':
    main()
