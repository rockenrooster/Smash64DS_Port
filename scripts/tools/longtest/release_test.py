"""The full test before a release on dev: every fighter through every mode, long matches, linked consoles.

  python scripts/tools/longtest/release_test.py --walk BUILD --net BUILD --gate BUILD --play BUILD [--lanes 5]
         [--only GROUP,..] [--list]

All four from the release's own code, by the build scripts:
  --walk  build_play_rom.ps1 -Build X -Extra 'NDS_MENU_WALK=1'
  --net   build_play_rom.ps1 -Build X -Extra 'NDS_NET_LAB_LOBBY=1','NDS_NET_LAB_SWEEP=1','NDS_NET_LAB_INPUT=1'
  --gate  build_gate_rom.ps1 -Build X
  --play  build_play_rom.ps1 -Build X: the ROM that goes out

Groups: camp (the 1P Game with each fighter), boards, train, vs, linked, gate (a match on every stage), soak (half an hour),
random (three hours of random buttons on the ROM that goes out, other buttons with every ROM: ../randomhand/README.md).
A job has a log under builds/longtest/ROMS/, and summary.txt there a line for each as it ends: `ok`, or `LOOK` and why.
ROMS is a number made of the four ROMs, so that a rebuilt one starts afresh, and the same command again does what is
left and what was not clean. A file `stop` in that folder ends it behind the running jobs.

Five emulators at once are the owner's limit for this test only (2026-12-25); the folders of places 3 and 4 (320 MB
each) are deleted at the end.
"""
import argparse
import hashlib
import os
import re
import shutil
import subprocess
import sys
import threading
import time

import watching
from watching import bench

HERE = os.path.dirname(os.path.abspath(__file__)).replace('\\', '/')
KINDS = 'Mario Fox DonkeyKong Samus Luigi Link Yoshi Falcon Kirby Pikachu Jigglypuff Ness'.split()
ADDED = {1: 'Falco', 2: 'Ganondorf', 3: 'Wolf', 4: 'Bowser', 5: 'Marth', 6: 'Roy', 7: 'Wario', 8: 'Peach', 9: 'Crash',
         10: 'LankyKong', 11: 'Sheik', 13: 'Sonic', 14: 'Dedede', 15: 'Piano', 16: 'MetaKnight', 17: 'GameWatch',
         18: 'Snake', 19: 'Ike', 20: 'Palutena'}
FIGHTERS = [(f'v{i}', n) for i, n in enumerate(KINDS)] + [(f'c{i}', n) for i, n in ADDED.items()] + [('v13', 'MetalMario')]
STAGES = [0, 1, 2, 3, 4, 5, 6, 7, 8, 41, 42, 43, 44, 13, 14, 16]
# Every stage has its match (Dream Land had none until 2026-12-25, and a stage program that did not load went unseen there):
# the nine of the first game for three minutes with all fighters in turn, the others for one.
MATCHES = [(r, 10600) for r in ('0.1.2.3/0.0.0.0:0', '4.5.6.7/0.0.0.0:1', '8.9.10.11/0.0.0.0:2', '1.7.1.6/1.2.3.4:3',
                                '7.7.0.1/5.6.7.8:4', '0.0.7.1/9.10.11.13:5', '2.5.4.8/0.0.0.0:6', '7.0.10.0/14.15.16.17:7',
                                '7.7.1.0/18.19.20.0:8')] + [(f'0.1.2.3/0.0.0.0:{g}', 3600) for g in STAGES[9:]]

# What fighter i of a match took from fighter j's attacks, in the game's own count.
TOOK = 'gSCManagerTransferBattleState.players[{}].total_damage_players[{}]'


def jobs_of(walk, net, gate, play, out):
    """[(group, name, command)], the longest first: at the end every lane has something short."""
    def tool(name, *args):
        return [sys.executable, f'{HERE}/{name}', *map(str, args)]

    def mode(group, name, what):
        return group, name, tool('modes.py', walk, what, '--tag', name, '--out', out)

    def consoles(name, *args):
        return 'linked', name, tool('linked.py', net, *args, '--tag', name, '--out', out)
    jobs = [mode('vs', 'vs-12', 'vs:12')]
    jobs += [('soak', f'soak-{n}', tool('soak.py', gate, r, 30, '--tag', 'soak', '--out', out))
             for n, r in (('sectorz', 'mixE:1'), ('hyrule', 'heavy:4'))]
    jobs += [consoles('linked-2', '--matches', 4, '--repro', 3),
             consoles('linked-lossy', '--matches', 3, '--repro', 3, '--loss', 100),
             consoles('linked-4', '--matches', 2, '--repro', 3, '--consoles', 4),
             consoles('linked-3', '--matches', 2, '--repro', 3, '--consoles', 3),
             mode('vs', 'vs-6', 'vs:6')]
    seed = int(out[-6:], 16)
    jobs += [('random', f'random-{i + 1}', [sys.executable, f'{os.path.dirname(HERE)}/random_hand.py', 'run', play,
                                          str(seed + i), '--minutes', '60', *(['--round', 'vs'] if i == 2 else [])])
             for i in range(3)]
    jobs += [mode('camp', f'camp-{n}', f'camp:{f}') for f, n in FIGHTERS]
    jobs += [('gate', f'match-{i + 1}', [sys.executable, f'{os.path.dirname(HERE)}/bench.py', gate, f'match{i + 1}', r,
                                       '--frames', str(n), '--jobs', '1', '--out', out, '--set', 'gNdsBattlePace=0',
                                       '--set', 'gNdsBattleExactTicks=1', '--set', 'gNdsLabItemRate=5',
                                       *(x for i in range(4) for j in range(4) if i != j for x in ('--extra', TOOK.format(i, j)))])
             for i, (r, n) in enumerate(MATCHES)]
    portraits = [(n, i) for i, n in enumerate(KINDS)] + [('MetalMario', 13)] + [(n, 64 + i) for i, n in ADDED.items()]
    jobs += [mode('train', f'train-{n}', f'train:{k}:{portraits[(i + 1) % len(portraits)][1]}:{STAGES[i % len(STAGES)]}')
             for i, (n, k) in enumerate(portraits)]
    for f, n in FIGHTERS:
        jobs += [mode('boards', f'targets-{n}', f'bonus1:{f}'), mode('boards', f'platforms-{n}', f'bonus2:{f}')]
    return jobs


def held(late, all_of_them):
    """How many pictures in a hundred came in time. The owner, 2026-12-25: 95 required, 97 preferred, 99 if it is cheap."""
    return next((p for p in (99, 97, 95) if 100 * late <= (100 - p) * all_of_them), 0)


def judge(group, command, code, text):
    """(clean, what to say of it)"""
    lines = [x.strip() for x in text.strip().split('\n') if x.strip()]
    if not lines:
        return False, 'it said nothing'
    if group == 'gate':
        m = re.search(r'vbi1-5 (\d+) (\d+) (\d+) (\d+) (\d+)', text)
        failed = re.search(r'gNdsNativeFailureLabCount=(\d+)', text)
        if code or not m or not failed:
            return False, lines[-1][-200:]
        on, *late = map(int, m.groups())
        heap = re.search(r'HeapFreeMin=(\d+)', text)
        fault = re.search(r'FAULT.*', text)
        asked = int(command[command.index('--frames') + 1])
        share = held(sum(late), on + sum(late))
        took = [sum(int(x) for x in re.findall(re.escape(TOOK.format(i, '')[:-1]) + r'\d\]=(\d+)', text)) for i in range(4)]
        return all(took) and not int(failed[1]) and not fault and on + sum(late) > 0.95 * asked and share > 0, \
            f'{on} pictures on time, {sum(late)} late (' + (f'P{share} held' if share else 'MISSES P95') + f'), lists not drawn {failed[1]}, lowest heap {heap[1]}, hurt by the others {took}' + \
            (f', {fault[0]}' if fault else '')
    said = lines[-1]
    if group == 'random':
        said = ' | '.join(x for x in lines if x.startswith(('seed', 'FIND', 'SHRINKS', 'sound'))) or said
    if group in ('camp', 'boards', 'train', 'vs'):
        speeds = [float(x) for x in re.findall(r': ([\d.]+) fps', text)]
        said = f"{len(speeds)} battles, slowest {min(speeds, default=0)} fps; {said}"
    return code == 0, said[-420:]


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    for x in ('walk', 'net', 'gate', 'play'):
        p.add_argument(f'--{x}', required=True)
    p.add_argument('--lanes', type=int, default=5)
    p.add_argument('--only', default='')
    p.add_argument('--list', action='store_true')
    a = p.parse_args()
    roms = [watching.rom_of(x)[0] for x in (a.walk, a.net, a.gate, a.play)]
    number = hashlib.sha256()
    for rom in roms:
        with open(rom, 'rb') as f:
            number.update(hashlib.file_digest(f, 'sha256').digest())
    out = f'{watching.OUT}/{number.hexdigest()[:12]}'
    jobs = [j for j in jobs_of(*(os.path.dirname(r) for r in roms), out) if not a.only or j[0] in a.only.split(',')]
    if a.list:
        for group, name, command in jobs:
            print(f"{group:7} {name:22} {' '.join(command[1:])}")
        return print(len(jobs), 'jobs,', out)
    os.makedirs(out, exist_ok=True)
    summary, stop = f'{out}/summary.txt', f'{out}/stop'
    if os.path.exists(stop):
        os.remove(stop)
    done = set()
    if os.path.exists(summary):
        with open(summary) as f:
            done = set(re.findall(r'^\S+ ok   (\S+)', f.read(), re.M))
    todo, lock, wrong = [j for j in jobs if j[1] not in done], threading.Lock(), []
    env = dict(os.environ)
    if a.lanes > 3:
        env['S64_RELEASE_TEST'] = '1'

    def say(text):
        with lock, open(summary, 'a') as f:
            f.write(text + '\n')
            print(text, flush=True)

    def lane():
        while True:
            with lock:
                if not todo or os.path.exists(stop):
                    return
                group, name, command = todo.pop(0)
            begun, log = time.time(), f'{out}/{name}.txt'
            with open(log, 'w') as f:
                code = subprocess.run(command, stdout=f, stderr=subprocess.STDOUT, env=env).returncode
            with open(log, errors='replace') as f:
                clean, what = judge(group, command, code, f.read())
            if not clean:
                wrong.append(name)
            say(f"{time.strftime('%H:%M')} {'ok  ' if clean else 'LOOK'} {name:22} {time.time() - begun:5.0f} s  {what}")
    say(f"== {time.strftime('%Y-%m-%d %H:%M')} {len(todo)} of {len(jobs)} jobs in {a.lanes} lanes: {' '.join(roms)}")
    lanes = [threading.Thread(target=lane) for _ in range(a.lanes)]
    for t in lanes:
        t.start()
        time.sleep(2)
    for t in lanes:
        t.join()
    if a.lanes > 3:
        for place in (3, 4):
            shutil.rmtree(f'{bench.MAIN}/builds/emulator-slots/{place}', ignore_errors=True)
    say(f"== {time.strftime('%Y-%m-%d %H:%M')} {'stopped, ' + str(len(todo)) + ' left' if todo else 'all done'}, "
        f"to look at: {', '.join(wrong) or 'nothing'}")
    sys.exit(1 if wrong or todo else 0)


if __name__ == '__main__':
    main()
