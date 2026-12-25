"""Two to four linked consoles play the wireless lab's matches; the game on each must stay the same to the bit.

  python scripts/tools/longtest/linked.py BUILD [--matches 3] [--consoles 2] [--loss PER_MILLE] [--repro N]
         [--set NAME=VALUE]... [--tag TAG]

BUILD    a wireless lab ROM: build_play_rom.ps1 -Extra 'NDS_NET_LAB_LOBBY=1','NDS_NET_LAB_SWEEP=1','NDS_NET_LAB_INPUT=1'.
         It finds the others in the lobby, sets up match after match and presses buttons by itself.
--loss   packets of a thousand that do not arrive.   --run   how many get lost in a row.
--repro  the sweep's match that is played every time (3: four fighters with every item).

A line a match and console: pictures a second, ticks, digests compared and unequal, waits for the other console. The last
line sums up. Exit code 1 for unequal digests, a broken-off match, a fault, or fewer matches than asked for.
The consoles share one emulator, whose clock holds them together (../linkclock/README.md).
"""
import argparse
import re
import sys

import watching

COUNTERS = {'compares': 'gNdsNetDigestCompares', 'desyncs': 'gNdsNetDesyncs', 'aborts': 'gNdsNetAborted',
            'conflicts': 'gNdsNetRecordConflicts', 'bad': 'gNdsNetPacketsBad', 'waits': 'gNdsNetWaits',
            'waited': 'gNdsNetWaitTicks', 'stalls': 'gNdsNetStallBatches', 'sent': 'gNdsNetPacketsSent',
            'got': 'gNdsNetPacketsRecv', 'lost': 'gNdsNetLabLost', 'undrawn': 'gNdsRendererNativeFailure.count'}


def listed(program, a):
    now = {'picture': 'gNdsBattlePlayablePacingPresentedFrames', 'refresh': 'sVBlankCount', 'tick': 'sNetTick'}
    w = watching.Watch(program)
    w.trap('main', 'main', poke={'gNdsNetLabLoss': a.loss, 'gNdsNetLabLossRun': a.run, 'gNdsNetLabPlayers': a.consoles,
                                 **({'gNdsNetLabSweepRepro': a.repro} if a.repro else {}),
                                 **{k: int(v, 0) for k, v in (x.split('=') for x in a.set)}})
    w.trap('begin', 'ndsNetBattleBegin', {'stage': 'gSCManagerBattleState->gkind', 'refresh': 'sVBlankCount'})
    w.trap('first', 'ndsNetBattleTickDone', now, after='begin')
    w.trap('end', 'ndsHostBattleFinish', {**now, **COUNTERS, 'late': 'gNdsBattlePaceLate', 'holds': 'gNdsNetHolds',
                                          'delay': 'gNdsNetDelay', 'rises': 'gNdsNetDelayRises'}, stop=a.matches)
    w.faults(now)
    w.trap('abort', 'ndsNetLockstepAbort', {**now, 'batch': 'gNdsNetDesyncBatch'}, regs=True)
    w.trap('refused', 'ndsCardRefused', now, regs=True)
    w.trap('unread', 'ndsCardWaitForFile', now, regs=True)
    w.add('tell', 'sNetTick', 'tick')
    w.add('tell', 'gNdsNetAutopilotMatches', 'matches')
    w.add('tell', 'gSCManagerSceneData.scene_curr', 'scene')
    w.add('watch', 'gNdsNetStallMaxVBlanks', 'longest')
    w.line('every e10')         # how far each one is, should they stand
    return w.text()


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('build')
    p.add_argument('--matches', type=int, default=3)
    p.add_argument('--consoles', type=int, default=2)
    p.add_argument('--loss', type=int, default=0)
    p.add_argument('--run', type=int, default=1)
    p.add_argument('--repro', type=int, default=0)
    p.add_argument('--set', action='append', default=[])
    p.add_argument('--tag', default='linked')
    p.add_argument('--timeout', type=int, default=5400)
    p.add_argument('--out', default=watching.OUT)
    a = p.parse_args()
    rom, elf = watching.rom_of(a.build)
    program = watching.Program(elf)
    logs, took = watching.linked(rom, listed(program, a), f'{a.out}/{a.tag}-#.log', a.consoles, a.timeout)
    print(f'== {a.consoles} consoles, {took:.0f} s')
    total, bad = {'compares': 0, 'desyncs': 0, 'aborts': 0, 'late': 0}, []
    slowest, played = 99.0, []
    for console, ev in enumerate(logs):
        stage, first, last, matches = '?', None, {}, 0
        for e in ev:
            if e.what == 'begin':
                stage = e.at['stage']
            elif e.what == 'first':
                first = e.at
            elif e.what in ('abort', 'fault', 'memory', 'sound', 'refused', 'unread'):
                bad.append(f"console {console} {e.what} at tick {e.at['tick']}: {e.where(program)}")
            elif e.what == 'end' and first:
                n = {k: e.at[k] - last.get(k, 0) for k in COUNTERS}
                last, matches = e.at, matches + 1
                refreshes = max(1, e.at['refresh'] - first['refresh'])
                fps = 60 * (e.at['picture'] - first['picture']) / refreshes
                slowest = min(slowest, fps)
                for k in ('compares', 'desyncs', 'aborts'):
                    total[k] += n[k]
                total['late'] += e.at['late']
                if n['undrawn']:
                    bad.append(f"console {console}: {n['undrawn']} lists not drawn")
                print(f"   console {console} match {matches} stage {stage}: {e.at['tick']} ticks, {fps:.1f} fps | compared "
                      f"{n['compares']} unequal {n['desyncs']} conflicts {n['conflicts']} bad {n['bad']} | waits "
                      f"{n['waits']}, {n['stalls']} of a refresh, "
                      f"{n['waited'] / max(1, n['waits']) / 33514:.2f} ms on average | late "
                      f"{e.at['late']} holds {e.at['holds']} delay {e.at['delay']} rises {e.at['rises']} | sent {n['sent']} "
                      f"got {n['got']} lost {n['lost']}")
        played.append(matches)
        waits = [f"{e.value} at tick {e.at['tick']}" for e in ev if e.what == 'longest' and e.value]
        print(f"   console {console}: longest waits in refreshes: {', '.join(waits[-3:]) or 'none'}")
    if total['desyncs'] or total['aborts']:
        bad.insert(0, 'the consoles did not play the same match')
    if min(played) < a.matches:
        bad.append(f'matches played on each console: {played}')
    print(f"{sum(played)} matches in all, compared {total['compares']}, unequal {total['desyncs']}, broken off "
          f"{total['aborts']}, slowest {slowest:.1f} fps, late {total['late']}, bad: {' | '.join(bad[:6]) or 'none'}", flush=True)
    sys.exit(1 if bad else 0)


if __name__ == '__main__':
    main()
