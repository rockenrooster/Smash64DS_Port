"""The walk ROM plays the other modes by itself, and each comes through or it is said why not.

  python scripts/tools/longtest/modes.py BUILD WHAT... [--tag TAG] [--out DIR]

BUILD   a playable ROM built with NDS_MENU_WALK=1 (build_play_rom.ps1 -Extra 'NDS_MENU_WALK=1'): a folder's path or
        a name under builds/.
WHAT    camp:F          the whole 1P Game, to the picture behind the credits: a level-9 CPU plays F, the enemies start at
                        300%, and they have to be hit to go
        bonus1:F        Break the Targets
        bonus2:F        Board the Platforms
        train:K0:K1:G   Training: portraits K0 and K1 on stage G
        vs:LAPS         so many battles in a row through the menus
        F is a fighter: v0 to v13 an original's portrait, c1 to c20 an added one.

One line a battle: its scene and stage, the frame rate as the console would have shown it, the battle's speed, in the 1P
Game the points each enemy took. Then the
lowest free heap of any scene and, behind "bad:", what must not be there: a crash, a full heap, a list the renderer
could not draw, a card that refused, a watchdog's report, a byte written to video memory (the hardware ignores it, the
emulator did not mind either: that is how missing pixels came to a real DS), a battle below 55 pictures a second, a stage
of the 1P Game where no enemy took a point or that was lost too often (hardly one hit Giant Donkey Kong in the release of 25
December 2026: at 300% he stood for minutes, where he is out in 11 seconds), a mode that did not come to its end. Exit code 1 if
anything was bad.

The emulator watches by itself (../watch/README.md) and plays the same frames as under the debugger, in less time.
"""
import argparse
import sys

import watching

SCENE, STAGE = 'gSCManagerSceneData.scene_curr', 'gSCManagerSceneData.spgame_stage'
VS, CREDITS_PICTURE, FIGHT, BONUS, TRAINING = 22, 55, 52, 53, 54          # include/sc/scene.h
# How often a level-9 CPU may fight a stage: twice, but the teams (18 Yoshis, 8 Kirbys, 30 polygons) wear one down (Captain
# Falcon needed three), and Master Hand, who keeps his 300 points, ends the run by its time.
FIGHTS = {1: 5, 8: 5, 12: 5, 13: 99}
NOBODY = 2                      # nFTPlayerKindNot: the slot has no fighter, and still the last one's numbers
# Of a battle's four slots: who has it, whether he is an enemy of the player, and the points he took.
SLOT = {'kind': 'pkind', 'enemy': 'is_spgame_enemy', 'took': 'total_damage_all'}
SLOW = 55                       # pictures a second; a battle's first second, which loads, keeps short ones below 60


def listed(program, walk, seconds):
    w = watching.Watch(program)
    w.trap('main', 'main', poke=walk)
    w.trap('scene', 'ndsSceneManagerEnter',
           {'now': SCENE, 'from': 'gSCManagerSceneData.scene_prev', 'stage': STAGE, 'heap': 'gNdsTaskmanGeneralHeapFreeMin'},
           {'gNdsTaskmanGeneralHeapFreeMin': -1})
    w.trap('battle', 'ndsHostBattleFinish',
           {'scene': SCENE, 'stage': STAGE, 'map': 'gSCManagerBattleState->gkind',
            'frames': 'gNdsBattlePlayablePacingPresentedFrames', 'now': 'sVBlankCount',
            'since': 'gNdsBattlePlayablePacingVBlankStart', 'ticks': 'gNdsBattlePlayablePacingLogicFrames',
            'late': 'gNdsBattlePaceLate',
            **{f'{label}{i}': f'gSCManagerBattleState->players[{i}].{field}' for i in range(4) for label, field in SLOT.items()}})
    here = {'scene': SCENE, 'stage': STAGE}
    w.faults(here)
    w.trap('undrawn', 'ndsRendererRecordNativeFailure', here, regs=True)
    for name, function in (('refused', 'ndsCardRefused'), ('unread', 'ndsCardWaitForFile'), ('nocard', 'ndsCardStop'),
                           ('stood', 'ndsFreezeDiagnosticsStallMarker')):
        w.trap(name, function, here, regs=True)
    w.add('watch', 'gNdsGxStallCount', 'chip')
    w.add('watch', 'gNdsAudioStorageFailures', 'soundcard')
    w.line('bytes')
    w.line(f'limit {seconds * 60:x}')
    return w.text()


def mode(what):
    """(words written at main(), how long it may take in the console's seconds, when it is over)"""
    kind, *rest = what.split(':')
    walk = {'gNdsMenuShellWalkRoute': 1}

    def fighter(f):
        walk['gNdsMenuShellWalk1PPortrait'] = int(f[1:]) if f[0] == 'v' else 255
        walk['gNdsP4OnePlayerContent'] = int(f[1:]) if f[0] == 'c' else 0

    def left(scene):
        return lambda ev: any(e.what == 'scene' and e.at['from'] == scene for e in ev)

    def at(scene):
        return lambda ev: any(e.what == 'scene' and e.at['now'] == scene for e in ev)
    if kind == 'camp':
        fighter(rest[0])
        walk['gNdsMenuShellWalk1PModeDowns'] = 0
        return walk, 1500, at(CREDITS_PICTURE)
    if kind in ('bonus1', 'bonus2'):
        fighter(rest[0])
        walk['gNdsMenuShellWalk1PModeDowns'] = 2 if kind == 'bonus1' else 3
        return walk, 300, left(BONUS)
    if kind == 'train':
        walk.update({'gNdsMenuShellWalk1PModeDowns': 1, 'gNdsMenuShellCssWalkTargetKind': int(rest[0]),
                     'gNdsMenuShellCssWalkTargetKind2': int(rest[1]), 'gNdsMenuShellSssWalkTargetGkind': int(rest[2])})
        return walk, 600, left(TRAINING)
    if kind == 'vs':
        laps = int(rest[0])
        return {'gNdsMenuShellWalkBudget': laps}, 260 * laps, \
            lambda ev: sum(e.what == 'battle' for e in ev) >= laps and ev[-1].what == 'scene' and ev[-1].at['from'] != VS
    sys.exit(f'what is {what}?')


def hurt(battle):
    """The points each enemy of the player took, in the game's own count. From whomever: a Pokemon of Saffron City may be the
    one that takes Pikachu out. A slot without a fighter still has what the stage before left in it."""
    a = battle.at
    return [a[f'took{i}'] for i in range(4) if a[f'enemy{i}'] and a[f'kind{i}'] != NOBODY]


def bad_of(program, ev, over):
    """What must not be there, in words."""
    said = []
    # These two only ever count up. A refresh can fall into the refill of their cache line and read what stood there
    # before (4294967295, and 0 again a refresh later): what they say at the end is what they are.
    for e in {e.what: e for e in ev if e.what in ('chip', 'soundcard')}.values():
        if e.value:
            said.append(f'{e.what} {e.value} at {e.frame // 60} s')
    for e in ev:
        where = f" at {e.frame // 60} s in scene {e.at['scene']} stage {e.at['stage']}" if 'scene' in e.at else ''
        if e.what in ('fault', 'memory', 'sound', 'refused', 'unread', 'nocard', 'stood'):
            said.append(f'{e.what}{where}: {e.where(program)}')
        elif e.what == 'undrawn':
            said.append(f"undrawn list{where}: owner {e.at['r0']}, list {e.at['r1']:x}, reason {e.at['r2']}")
        elif e.what == 'battle' and 60 * e.at['frames'] < SLOW * (e.at['now'] - e.at['since']):
            said.append(f"slow battle in scene {e.at['scene']} on stage {e.at['map']}")
        elif e.what == 'bytes':
            by, caller = program.name(e.at['pc'] - 8), program.name(e.at['lr'])
            said.append(f"byte written to {e.at['addr']:x} by {by}, called by {caller}")
    fights = {}
    for e in ev:
        if e.what == 'battle' and e.at['scene'] == FIGHT:
            fights.setdefault(e.at['stage'], []).append(sum(hurt(e)))
    said += [f'no enemy took a point on stage {stage}' for stage, took in fights.items() if not any(took)]
    said += [f'stage {stage} was fought {len(took)} times' for stage, took in fights.items()
             if len(took) > FIGHTS.get(stage, 2)]
    if not over and not any(e.what in ('fault', 'memory', 'sound') for e in ev):
        said.append('did not come to its end')
    return list(dict.fromkeys(said))


def one(program, rom, what, log):
    walk, seconds, until = mode(what)
    # Some seconds more: the walk leaves the picture behind the credits alone, and it has to appear.
    ev, took, over = watching.play(rom, listed(program, walk, seconds), log, 90 + 3 * seconds, until, linger=4)
    over = over and until(ev)
    print(f'== {what} ({ev[-1].frame / 60:.0f} s of the console in {took:.0f} s)')
    for e in ev:
        if e.what == 'battle':
            a, long = e.at, max(1, e.at['now'] - e.at['since'])
            print(f"   scene {a['scene']} stage {a['stage']} map {a['map']}: {60 * a['frames'] / long:.1f} fps, "
                  f"speed {100 * a['ticks'] / long:.0f}%, {long / 60:.0f} s, late {a['late']}"
                  + (f', enemies took {hurt(e)}' if a['scene'] == FIGHT else ''))
    heap = [e.at['heap'] for e in ev if e.what == 'scene' and e.at['heap'] < 4000000]
    way = [str(e.at['now']) for e in ev if e.what == 'scene']
    bad = bad_of(program, ev, over)
    print(f"   lowest heap {min(heap, default='-')}, scenes {len(way)}, last {way[-1] if way else '-'}, "
          f"bad: {' | '.join(bad[:6]) or 'none'}", flush=True)
    return not bad


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('build')
    p.add_argument('what', nargs='+')
    p.add_argument('--tag', default='mode')
    p.add_argument('--out', default=watching.OUT)
    a = p.parse_args()
    rom, elf = watching.rom_of(a.build)
    program = watching.Program(elf)
    clean = [one(program, rom, w, f"{a.out}/{a.tag}-{w.replace(':', '_')}.log") for w in a.what]
    sys.exit(0 if all(clean) else 1)


if __name__ == '__main__':
    main()
