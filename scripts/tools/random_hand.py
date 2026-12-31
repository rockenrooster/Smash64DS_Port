"""A random hand at the buttons of a play ROM, for hours (scripts/tools/randomhand/README.md).

  python scripts/tools/random_hand.py run BUILD SEED[-SEED] [--minutes N] [--round vs] [--time FUNCTION,...] [--exe MELONDS]
                                          [--card IMAGE] [--keep]
      a session of N minutes of the console's time (60) for each seed; files in builds/randomhand/SEED.*, and what they found
      --round vs: a player's evening, one match after the other; without it everything there is
      --time: what these functions of the program cost, scene by scene
  python scripts/tools/random_hand.py report LOG... [--elf ELF]
      what the hand has reached, and what it has found, over all these sessions; with the ELF the names of scenes and functions
  python scripts/tools/random_hand.py habits ELF            the habits, as the emulator reads them

The same seed, ROM and card do the same again, to the refresh. run and report end with 1 when there was a find."""
import argparse
import collections
import glob
import os
import re
import shutil
import struct
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))).replace('\\', '/')
BIN = 'C:/devkitPro/devkitARM/bin/arm-none-eabi-'
TARGET = 'smash64ds'
CLOCK = '2026,12,25,12,0,0'

# ---------------------------------------------------------------- the habits
# (A step is KEYS:MIN-MAX refreshes. A B X Y L R, S Start, E Select, u d l r, ? any direction, = the same again, - none.)

MENU = '''
do 30 ok A:2-4,-:6-30
do 6 start S:2-4,-:6-30
do 8 back B:2-4,-:6-30
do 13 up u:2-5,-:4-16 x1-3
do 17 down d:2-5,-:4-16 x1-3
do 8 left l:2-5,-:4-16 x1-4
do 9 right r:2-5,-:4-16 x1-4
do 3 hold ?:20-70,-:4-10
do 2 shoulder_l L:2-4,-:6-20
do 2 shoulder_r R:2-4,-:6-20
do 1 x X:2-4,-:6-20
do 1 y Y:2-4,-:6-20
do 1 select E:2-4,-:6-20
do 3 two ?A:2-4,-:6-20
do 1 three SAB:2-4,-:6-20
do 2 mash A:2-3,-:2-3 x3-12
do 1 hold_b B:50-120,-:4-10
do 4 wait -:30-240
'''
UNLOCK = 'do 5 unlock E:2-4,-:6-40\n'          # SELECT there gives every fighter, stage and menu
# The hand of a select goes 4 units a refresh and stops at the edges, 75 refreshes from left to right, 58 from top to bottom: from
# a corner it finds a portrait (11 to a row, three rows from the top), or the cards of the players along the bottom. B calls the
# token back (in the 1P selects it leaves when none is placed), A takes the one under the hand and lets it go again.
SELECT = '''
do 26 move ?:6-40,-:2-8
do 16 pick A:2-4,-:6-24
do 8 place ul:75-80,d:11-32,r:1-75,A:2-4,-:4-20
do 8 place_go ul:75-80,d:11-32,r:1-75,A:2-4,-:12-24,S:2-4,-:10-40
do 5 card dl:75-80,u:18-23,r:1-75,A:2-4,-:4-20 x1-2
do 14 go S:2-4,-:10-40
do 3 back B:2-4,-:6-20
do 1 leave B:60-90,-:10-30
do 2 shoulder_l L:2-4,-:6-20
do 2 shoulder_r R:2-4,-:6-20
do 2 x X:2-4,-:6-20
do 2 y Y:2-4,-:6-20
do 1 select E:2-4,-:6-20
do 2 two ?A:2-6,-:4-10
do 1 mash A:2-3,-:2-3 x3-10
do 3 wait -:30-240
'''
CAST = SELECT + '''
do 12 change B:2-4,-:3-6,ul:75-80,d:11-32,r:1-75,A:2-4,-:4-20
do 8 change_go B:2-4,-:3-6,ul:75-80,d:11-32,r:1-75,A:2-4,-:12-24,S:2-4,-:10-40
do 4 carry A:2-4,-:4-10,?:6-40,?:4-30,A:2-4,-:4-20
'''
STAGES = '''
do 40 move ?:3-5,-:3-8 x1-6
do 5 hold ?:20-70,-:2-8
do 20 pick A:2-4,-:6-24
do 4 go S:2-4,-:10-40
do 4 back B:2-4,-:6-20
do 2 two ?A:2-6,-:4-10
do 1 other LREXY:2-4,-:6-20
do 5 wait -:30-240
'''
FIGHT = '''
do 88 walk ?:8-50
do 72 attack ?A:3-8,-:1-6 x1-3
do 56 special ?B:3-10,-:1-8
do 48 jump ?Y:4-10,=A:3-6
do 10 jump_x X:3-8,?B:3-8
do 20 shield L:5-40
do 8 roll L:4-8,L?:4-8
do 16 grab ?R:3-6,-:8-20,?:3-8
do 4 taunt E:3-5
do 8 wait -:20-90
do 3 pause S:3-4,-:20-200,S:3-4,-:5-20
do 1 pause_play S:3-4,?A:3-8,?B:3-8,=:10-40,S:3-4
do 1 quit S:3-4,-:20-90,ABLR:6-20,-:10-60
do 1 again S:3-4,-:20-60,E:3-5,-:10-60
'''
SCREENS = '''
do 40 ok A:2-4,-:10-60
do 22 start S:2-4,-:10-60
do 5 back B:2-4,-:10-60
do 6 any ?:3-20,-:4-20
do 4 mash A:2-3,-:2-3 x3-12
do 1 three SAB:2-4,-:6-20
do 1 shoulders LR:2-10,-:6-20
do 21 wait -:60-400
'''

# A player's evening (--round vs): from the title into a match, through its Results and into the next one. What leads
# elsewhere is seldom, and what is elsewhere is soon left.
VERSUS = {
    'Title': 'do 60 start S:2-4,-:20-90\ndo 10 select E:2-4,-:20-60\ndo 10 wait -:60-400\ndo 5 any ?A:2-4,-:10-30\n',
    'ModeSelect': 'do 40 vs d:3-4,-:12-24,A:3-4,-:30-60\ndo 40 ok A:3-4,-:30-60\ndo 8 move ?:3-5,-:8-20\ndo 4 back B:3-4,-:20-60\ndo 6 wait -:30-200\n',
    'VSMode': 'do 30 ok A:3-4,-:20-60\ndo 10 up u:3-4,-:8-20\ndo 10 down d:3-4,-:8-20\ndo 6 left l:3-4,-:8-20 x1-3\ndo 6 right r:3-4,-:8-20 x1-3\n'
              'do 30 next d:3-4,-:8-20,A:3-4,-:20-60\ndo 5 back B:3-4,-:20-60\ndo 4 wait -:30-200\n',
}
VERSUS.update(dict.fromkeys(('1PMode', 'Option', 'Data', 'VSOptions', 'VSItemSwitch', 'SoundTest', 'VSRecord', 'Characters', 'BackupClear',
                             '1PGamePlayers', 'Players1PTraining', '1PBonus1Players', '1PBonus2Players'),
                            'do 70 back B:3-60,-:20-60\ndo 10 move ?:3-10,-:8-20\ndo 5 wait -:30-100\n'))

# What the scenes are to the hand: its habits there, for how many seconds a picture may stand still (0: as long as it
# likes), and for how many it may stay. A menu gets no "still": it waits for the hand.
SCENES = {
    '1PMode': (MENU, 0, 900), 'VSMode': (MENU, 0, 900), 'VSOptions': (MENU + UNLOCK, 0, 900), 'VSItemSwitch': (MENU, 0, 900),
    'ModeSelect': (MENU, 0, 900), 'Title': (MENU, 0, 900), 'Option': (MENU, 0, 900), 'Data': (MENU, 0, 900),
    'SoundTest': (MENU, 0, 900), 'VSRecord': (MENU, 0, 900), 'Characters': (MENU, 0, 900), 'BackupClear': (MENU, 0, 900),
    'ScreenAdjust': (MENU, 0, 900), '1PContinue': (MENU, 0, 900),
    'PlayersVS': (CAST, 0, 1200), '1PGamePlayers': (SELECT, 0, 1200), 'Players1PTraining': (SELECT, 0, 1200),
    '1PBonus1Players': (SELECT, 0, 1200), '1PBonus2Players': (SELECT, 0, 1200), 'Maps': (STAGES, 0, 900),
    'VSBattle': (FIGHT, 15, 7200), '1PGame': (FIGHT, 15, 3600), '1PBonusStage': (FIGHT, 15, 1800),
    '1PTrainingMode': (FIGHT, 15, 3600), 'AutoDemo': (FIGHT, 15, 900), 'Explain': (FIGHT, 15, 900),
    'VSResults': (SCREENS, 0, 900), 'Message': (SCREENS, 0, 900), '1PIntro': (SCREENS, 0, 600), '1PChallenger': (SCREENS, 0, 600),
    '1PStageClear': (SCREENS, 0, 600), '1PScoreUnk': (SCREENS, 0, 600), 'Congra': (SCREENS, 0, 900), 'Ending': (SCREENS, 0, 1200),
    'Staffroll': (SCREENS, 0, 1800), 'Startup': (SCREENS, 0, 120),
}
# In which scene which word is the row, the page or the choice a player has before him.
ROWS = {
    'ModeSelect': ['sMenuModeCursor'], 'VSMode': ['sMenuVsCursor', 'sMenuVsRule', 'sMenuVsNet', 'sMenuVsJoin'],
    'VSOptions': ['sMenuVsOptionsCursor'], 'VSItemSwitch': ['sMenuItemsCursor'], 'Option': ['sMenuOptionCursor'],
    'Data': ['sMenuDataCursor'], 'BackupClear': ['sMenuBackupCursor', 'sMenuBackupMenuKind', 'sMenuBackupYesOrNo'],
    'SoundTest': ['sMenuSoundCursor'], 'VSRecord': ['sMenuVsRecordView'], 'Characters': ['sMenuCharactersPage'],
    '1PMode': ['gNdsOnePlayerModeNativeLastOption'],
}
FIGHTS = ('VSBattle', '1PGame', '1PBonusStage', '1PTrainingMode')
WATCHES = {
    'load': 'gNdsBackupLoadResult', 'writes': 'gNdsBackupWriteCount', 'badwrites': 'gNdsBackupWriteFailCount',
    'bgm': 'gNdsAudioBgmTrackID', 'playing': 'gNdsAudioBgmPlaying', 'streamed': 'gNdsAudioBgmStreamedBytes',
    'scenes': 'gNdsSceneManagerEnterCount', 'heapmin': 'gNdsTaskmanGeneralHeapFreeMin', 'topmin': 'gNdsTaskmanLibcTopChunkMin',
    'stalls': 'gNdsGxStallCount', 'beat': 'gNdsFreezeDiagnosticsHeartbeat', 'file': 'gNdsRelocAssetOpenFailAsset',
    'shots': 'gNdsWeaponRendererKindMask',
}
ALARMS = {                      # name: (word, op, value)
    'freeze': ('gNdsFreezeDiagnosticsReportKind', '!', 0), 'engine': ('gNdsGxStallCount', '>', 0), 'card': ('gNdsCardRefusals', '>', 0),
    'cardstop': ('gNdsCardStops', '>', 0), 'memory': ('gNdsSyMallocOverflowCount', '>', 0), 'badwrite': ('gNdsBackupWriteFailCount', '>', 0),
}
COUNTERS = re.compile(r'gNds\w*(Fail(s|ed|ure|ures|Count|ureCount)?|Reject(s|ed|Count|edCount|edDrawCount)?|Refus(als|ed|edCount)|Overflow(s|Count)?'
                      r'|OverrunCount|Mismatch(es|Count)?|Unsupported\w*Count|Unregistered\w*Count|MissingOpponentCount|TapLostCount|OverflowFrames'
                      r'|PanicCount|ErrorStopCount|SeamMissCount|PoolExhaustCount|EventDropCount|AbortCount|ThreadsDropped|PacketsBad|StillsMissing'
                      r'|FileMissingCount|BadIdCount|BadDescKind|P4\w+Misses)$')
# They count what is no fault: a row that is refused with a sound, a clip that the full animation cache reads from the card,
# a particle that has faded out, the arena's search for its size at the start; and what an alarm has already.
KNOWN = {'gNdsParticleSubmitFailCount', 'gNdsAnimCacheRejects', 'gNdsAnimCacheArenaOverflows', 'gNdsAnimCacheRejectedUniqueCount',
         'gNdsMenuShellDeniedCount', 'gNdsMenuShellCssDropRefuseCount', 'gNdsMenuShellCssStartDeniedCount', 'gNdsCardRefusals',
         'gNdsSyMallocOverflowCount', 'gNdsBackupWriteFailCount', 'gNdsFastTimingMismatch', 'gNdsTaskmanArenaAllocFailCount'}

# A counter that counts something harmless besides: a find of it by way of this function is none.
HARMLESS = {
    'gNdsAudioFgmReadFailCount': 'ndsAudioFgmPrefetch',             # a menu's sound finds no room ahead of its time
    'gNdsRelocAssetOpenFailCount': 'ndsRelocAddStatusNode',         # the scene's list of files is full, of motions
    'gNdsSceneManagerUnregisteredEnterCount': 'mnStartupStartScene',    # the logo, at a start and after GAME OVER
}


def symbols(elf, kinds='bBdD'):
    out = subprocess.run([BIN + 'nm', '-S', elf], capture_output=True, text=True, check=True).stdout
    return {p[3]: (int(p[0], 16), int(p[1], 16)) for p in (line.split() for line in out.splitlines()) if len(p) == 4 and p[2] in kinds}


def ask(elf, questions):
    """{name: number} from the program's own debug information."""
    args = [x for name, what in questions.items() for x in ('-ex', f'printf "{name}=%d\\n", (int)({what})')]
    out = subprocess.run([BIN + 'gdb', '-batch', '-nx', *args, elf], capture_output=True, text=True).stdout
    found = {n: int(v) for n, v in re.findall(r'^(\w+)=(-?\d+)$', out, re.M)}
    if missing := set(questions) - set(found):
        sys.exit(f'{elf} does not know {", ".join(sorted(missing))}')
    return found


def kinds(elf, enum):
    """{number: name} of one of the game's enumerations, as far as a mask of 32 bits goes"""
    args = [x for k in range(32) for x in ('-ex', f'output (enum {enum}){k}', '-ex', 'echo \\n')]
    out = subprocess.run([BIN + 'gdb', '-batch', '-nx', *args, elf], capture_output=True, text=True).stdout
    return {k: m[1] for k, line in enumerate(out.splitlines()) if (m := re.search(rf'n{enum}(\w+)$', line.strip()))}


def habits(elf, versus=False, times=()):
    """-> the habits' text and {number: name} of the scenes"""
    where = symbols(elf)
    kinds = ask(elf, {f'k_{n}': f'nSCKind{n}' for n in SCENES})
    kinds = {n[2:]: v for n, v in kinds.items()}
    field = lambda f: f'(int)&((SCBattleState *)0)->{f}'
    at = ask(elf, {'gkind': field('gkind'), 'rules': field('game_rules'), 'teams': field('is_team_battle'), 'status': field('game_status'),
                   'items': field('item_appearance_rate'), 'time': field('time_limit'), 'stocks': field('stocks'),
                   'fkind': field('players[0].fkind'), 'pkind': field('players[0].pkind'), 'next': 'sizeof(SCPlayerData)',
                   'paused': 'nSCBattleGameStatusPause', 'stage': '(int)&((SCCommonData *)0)->spgame_stage',
                   'heapptr': '(int)&((SYMallocRegion *)0)->ptr', 'heapend': '(int)&((SYMallocRegion *)0)->end'})
    scene = where['gSCManagerSceneData'][0]
    battle = where['gSCManagerBattleState'][0]
    lines = ['# written by scripts/tools/random_hand.py', f'place {scene:X} 1', 'at * somewhere stuck=900', MENU]
    for name, (does, still, stuck) in SCENES.items():
        does = VERSUS.get(name, does) if versus else does
        lines += [f'at {kinds[name]} {name}' + (f' still={still}' if still else '') + f' stuck={stuck}', does]
    lines.append(f"calm {battle:X}>{at['status']:X} 1 {at['paused']}")
    lines += [f'watch {name} {where[word][0]:X} 4' for name, word in WATCHES.items() if word in where]
    heap = where['gSYTaskmanGeneralHeap'][0]
    lines += [f"watch heapptr {heap + at['heapptr']:X} 4", f"watch heapend {heap + at['heapend']:X} 4"]
    if '__malloc_av_' in where:                         # newlib: its bins, and the third word is the chunk at the heap's end
        lines.append(f"watch top {where['__malloc_av_'][0] + 8:X}>4 4")
    for name, rows in ROWS.items():
        lines += [f'count {row} {where[row][0]:X} {min(4, where[row][1])} {scene:X} 1 {kinds[name]}' for row in rows if row in where]
    for name in FIGHTS:
        here = f'{scene:X} 1 {kinds[name]}'
        lines += [f'count {name}.{f} {battle:X}>{at[f]:X} 1 {here}' for f in ('gkind', 'rules', 'teams', 'items', 'time', 'stocks', 'status')]
        for i in range(4):
            lines.append(f"count {name}.fighter{i} {battle:X}>{at['fkind'] + i * at['next']:X} 1 {here}")
            lines.append(f"count {name}.kind{i} {battle:X}>{at['pkind'] + i * at['next']:X} 1 {here}")
            if 'gNdsP4PlayerContent' in where:
                size = where['gNdsP4PlayerContent'][1] // 4
                lines.append(f"count {name}.content{i} {where['gNdsP4PlayerContent'][0] + i * size:X} {size} {here}")
    lines.append(f"count 1PGame.stage {scene + at['stage']:X} 1 {scene:X} 1 {kinds['1PGame']}")
    lines += [f'alarm {name} {where[word][0]:X} 4 {op} {value}' for name, (word, op, value) in ALARMS.items() if word in where]
    code = symbols(elf, 'tT') if times else {}
    if missing := set(times) - set(code):
        sys.exit(f'{elf} has no function {", ".join(sorted(missing))} (part of another one?)')
    lines += [f'time {n} {code[n][0]:X}' for n in times]
    lines += [f'rise {n} {a:X} 4' for n, (a, size) in sorted(where.items()) if size == 4 and COUNTERS.match(n) and n not in KNOWN]
    return '\n'.join(lines) + '\n', {v: n for n, v in kinds.items()}


# ---------------------------------------------------------------- the report

FIND = re.compile(r'^FIND (\S+) value=(\d+) refresh=(\d+) step=(\d+) place=(\d+)(.*)$')
PLACE = re.compile(r'^PLACE (\d+) from=(\d+) refresh=(\d+) step=(\d+) stayed=(\d+)(.*)$')
TIME = re.compile(r'^TIME (\S+) refresh=(\d+) place=(\d+) calls=(\d+) cycles=(\d+) longest=(\d+) busiest=(\d+)$')
SOUND = re.compile(r'^SOUND channel=(\d+) source=(\w+) since=(\d+) refresh=(\d+) place=(\d+) control=(\w+)$')


def values(text):
    return {n: int(v) for n, v in re.findall(r'(\w+)=(\d+)(?!\S)', text)}


def callers(elf, chains):
    """Chains of addresses as FIND lines have them (by=) -> 'function file:line < ...' for each"""
    wanted = [(int(a, 16) & ~1) - (0 if i == 0 else 2) for chain in chains for i, a in enumerate(chain)]    # behind a call: the call itself
    if not wanted:
        return []
    out = iter(subprocess.run([BIN + 'addr2line', '-f', '-s', '-e', elf], input='\n'.join(f'{a:X}' for a in wanted), capture_output=True, text=True).stdout.splitlines())
    said = []
    for chain in chains:
        where = [(next(out, '?'), next(out, '?').split(' (')[0]) for _ in chain]
        said.append(' < '.join(f'{f} {line}' for i, (f, line) in enumerate(where) if f != '??' and (i == 0 or where[i - 1][0] != f)))
    return said


def first_steps(chain):
    """What two finds must share to be the same way (the second is the link register: any call before)."""
    return chain[:1] + chain[2:6]


def report(logs, names, elf=None):
    """The sessions' logs -> lines, and how many finds there are."""
    finds, places, steps, refreshes, ended = [], collections.Counter(), 0, 0, 0
    seen, sounds, trends, stayed, costs = collections.defaultdict(collections.Counter), [], [], collections.Counter(), collections.defaultdict(list)
    who = lambda n: names.get(int(n), str(n))
    for path in logs:
        tops = []
        last, here, music = 0, None, None
        for line in open(path, encoding='utf-8', errors='replace'):
            if m := FIND.match(line):
                by = re.search(r' by=([0-9A-F,]+)', m[6])
                finds.append((path, m[1], int(m[2]), int(m[3]), int(m[4]), who(m[5]), tuple(by[1].split(',')) if by else ()))
            elif m := TIME.match(line):
                costs[m[1], who(m[3])].append(tuple(map(int, m.groups()[3:])))
            elif line.startswith('WATCH '):
                v = values(line)
                now = tuple(v.get(n) for n in ('playing', 'bgm', 'streamed'))
                if now == music and now[0] == 1:
                    trends.append(f"{os.path.basename(path)}: music {now[1]} plays without new data at refresh {v['refresh']} in {who(v['place'])}")
                music = now
            elif m := PLACE.match(line):
                music = None
                places[who(m[1])] += 1
                v = values(m[6])
                stayed[here] += int(m[3]) - last
                last, here = int(m[3]), who(m[1])
                if v.get('top', ~0 & 0xFFFFFFFF) != 0xFFFFFFFF:
                    tops.append((last, v['top'] & ~3))
            elif m := SOUND.match(line):
                sounds.append((path, *m.groups()))
            elif line.startswith('END '):
                ended += 1
                steps += int(re.search(r'step=(\d+)', line)[1])
                stayed[here] += int(re.search(r'refresh=(\d+)', line)[1]) - last
                last = int(re.search(r'refresh=(\d+)', line)[1])
        refreshes += last
        # The room at the end of libc's heap where scenes begin, in the middle of the session and at its end: what is lost for good
        # is missing at the best of the later ones too. (Right after a match it is always small, and at the start it is not yet used.)
        third = len(tops) // 3
        if third >= 4:
            early, late = max(tops[third:2 * third], key=lambda x: x[1]), max(tops[2 * third:], key=lambda x: x[1])
            if early[1] - late[1] > 1024:
                trends.append(f'{os.path.basename(path)}: {early[1]} bytes at refresh {early[0]}, not more than {late[1]} from {tops[2 * third][0]} on')
        if os.path.exists(path + '.count'):
            for line in open(path + '.count', encoding='utf-8'):
                _, name, value, n = line.split()
                seen[name][int(value)] += int(n)
    drawn = 0                                           # a bit for each kind of shot, all scenes together
    for path in logs:
        for word in re.findall(r' shots=(\d+)', open(path, encoding='utf-8', errors='replace').read()):
            drawn |= int(word)
    lines = [f'{len(logs)} sessions ({ended} to their end), {refreshes / 59.83 / 3600:.1f} hours of the console, {steps} deeds, '
             f'{sum(places.values())} scenes, {len(places)} of {len(names)} kinds']
    lines.append('scenes: ' + ', '.join(f'{n} {c}' for n, c in places.most_common()))
    lines.append('time spent: ' + ', '.join(f'{n} {100 * c / max(1, sum(stayed.values())):.0f}%' for n, c in stayed.most_common(8) if n))
    for (name, place), rows in sorted(costs.items()):
        calls, cycles, longest, busiest = sum(r[0] for r in rows), sum(r[1] for r in rows), max(r[2] for r in rows), max(r[3] for r in rows)
        lines.append(f'{name} in {place}: {calls} calls, {cycles / 2 / calls:.0f} ticks each, at most {longest / 2:.0f}, {busiest / 2:.0f} in one refresh, '
                     f'{cycles / 2 / max(1, stayed[place]):.2f} a refresh')
    missing = [n for n in names.values() if n not in places]
    lines.append('never seen: ' + (', '.join(missing) or 'none'))
    shots = kinds(elf, 'WPKind') if elf and drawn else {}
    if shots:
        lines.append(f'shots drawn, {bin(drawn).count("1")} of {len(shots)} kinds: ' + ', '.join(n for k, n in shots.items() if drawn >> k & 1)
                     + '; not: ' + ', '.join(n for k, n in shots.items() if not drawn >> k & 1))
    lines += [f'{name}: {len(c)} values, ' + ' '.join(f'{v}' for v in sorted(c)) for name, c in sorted(seen.items())]
    lines += [('' if 'music' in t else 'SHRINKS ') + t for t in trends]
    for path, channel, source, since, refresh, place, control in sounds:
        lines.append(f'sound: {os.path.basename(path)} channel {channel} plays {source} since refresh {since}, still at {refresh} in {who(place)} ({control})')
    ways = {first_steps(f[6]): f[6] for f in reversed(finds) if f[6]} if elf else {}
    said = dict(zip(ways, callers(elf, list(ways.values()))))
    harmless = collections.Counter()
    for f in finds:
        if f[1] in HARMLESS and f'{HARMLESS[f[1]]} ' in said.get(first_steps(f[6]), ''):
            harmless[f[1]] += 1
    finds = [f for f in finds if not (f[1] in HARMLESS and f'{HARMLESS[f[1]]} ' in said.get(first_steps(f[6]), ''))]
    for (name, place), found in sorted(collections.Counter((f[1], f[5]) for f in finds).items()):
        first = next(f for f in finds if (f[1], f[5]) == (name, place))
        lines.append(f'FIND {name} in {place}, {found} times; first: {os.path.basename(first[0])}, value {first[2]}, refresh {first[3]}, step {first[4]}')
        # Who it was: the ways that differ in their first four steps, the usual ones first.
        lines += [f'    {n}x by {text}' for text, n in collections.Counter(
            said[first_steps(f[6])] for f in finds if (f[1], f[5]) == (name, place) and first_steps(f[6]) in said).most_common(4)]
    if harmless:
        lines.append('harmless: ' + ', '.join(f'{name} by way of {HARMLESS[name]} {n}' for name, n in sorted(harmless.items())))
    return lines, len(finds) + len(trends)


# ---------------------------------------------------------------- a session

def settings(folder, card):
    """No debugger, and a card that can be written, all of it: an image ends with the last thing on it, and what the
    emulator would write behind that end is lost without a word, unless the file beside it says how large the card is."""
    with open(card, 'rb') as f:
        begins, sectors = struct.unpack_from('<II', f.read(512), 446 + 8)
    with open(card + '.idx', 'w', encoding='utf-8', newline='\n') as f:
        f.write(f'SIZE {(begins + sectors) * 512}\n')
    path = folder + 'melonDS.toml'
    t = open(path, encoding='utf-8').read()
    t = re.sub(r'(?m)^GdbEnabled = \w+', 'GdbEnabled = false', t)
    t = re.sub(r'(?ms)(\[(?:Instance0\.)?Gdb\][^\[]*?Enabled = )\w+', r'\1false', t)
    n = re.sub(r'(?s)(\[DLDI\][^\[]*?ImagePath = ")[^"]*(")', lambda m: m[1] + card + m[2], t, count=1)
    n = re.sub(r'(?s)(\[DLDI\][^\[]*?ReadOnly = )\w+', r'\1false', n, count=1)
    if card not in n:
        sys.exit('no DLDI image in the settings of the emulator')
    open(path, 'w', encoding='utf-8').write(n)


def play(folder, rom, log, plan, seed, refreshes, limit):
    """One start of the emulator -> how it ended"""
    if os.path.exists(log):
        os.remove(log)
    env = dict(os.environ, MELONDS_HAND=str(seed), MELONDS_HAND_HABITS=plan, MELONDS_HAND_LOG=log, MELONDS_HAND_END=str(refreshes),
               MELONDS_RTC=CLOCK, MELONDS_NO_ACTIVATE='1')
    hide = subprocess.STARTUPINFO()
    hide.dwFlags, hide.wShowWindow = subprocess.STARTF_USESHOWWINDOW, 7
    e = subprocess.Popen([folder + 'melonDS.exe', rom], cwd=folder, startupinfo=hide, env=env,
                         creationflags=subprocess.BELOW_NORMAL_PRIORITY_CLASS, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    start, grown, size = time.time(), time.time(), 0
    try:
        while True:
            time.sleep(1)
            now = os.path.getsize(log) if os.path.exists(log) else 0
            if now != size:
                size, grown = now, time.time()
                with open(log, 'rb') as f:
                    f.seek(max(0, now - 4096))
                    tail = f.read().decode('utf-8', 'replace')
                if re.search(r'^END ', tail, re.M):
                    return 'ended'
                if tail.startswith('BAD HABIT'):
                    sys.exit(tail)
            if e.poll() is not None:
                return f'the emulator ended by itself ({e.returncode})'
            if time.time() - grown > 300:
                return 'no line for five minutes'
            if time.time() - start > limit:
                return 'out of time'
    finally:
        if e.poll() is None:
            e.kill()
        e.wait()


def run(args):
    sys.path.insert(0, f'{ROOT}/scripts/tools')
    import bench
    exe = args.exe or bench.CHECKING
    if not os.path.exists(exe):
        sys.exit(f'{exe} is missing: scripts/tools/randomhand/README.md')
    folder = args.build if os.path.isdir(args.build) else f'{ROOT}/builds/{args.build}'
    rom, elf = f'{folder}/{TARGET}.nds'.replace('\\', '/'), f'{folder}/{TARGET}.elf'
    out = f'{ROOT}/builds/randomhand'
    os.makedirs(out, exist_ok=True)
    text, names = habits(elf, args.round == 'vs', [f for f in args.time.split(',') if f])
    first, _, last = args.seeds.partition('-')
    logs, worst = [], 0
    for seed in range(int(first), int(last or first) + 1):
        plan, log, card = (f'{out}/{seed}.{x}' for x in ('habits', 'log', 'img'))      # of its own: others may run beside it
        for old in glob.glob(f'{out}/{seed}.*'):
            os.remove(old)
        with open(plan, 'w', encoding='utf-8') as f:
            f.write(text)
        with bench.emulator_slot() as place:
            home = bench.emulator(place, 4960 + 4 * place, exe)
            bench.need_rom(rom)
            shutil.copyfile(args.card or home + 'storage/dldi.bin', card)
            settings(home, card)
            how = play(home, rom, log, plan, seed, args.minutes * 3590, args.minutes * 60 * 6 + 600)
            # The save it leaves is read at the next start: a hand that does nothing, and the words it watches.
            idle = [line for line in text.splitlines() if line.startswith(('place', 'watch'))]
            with open(f'{out}/{seed}.idle', 'w', encoding='utf-8') as f:
                f.write('\n'.join(idle + ['at * somewhere', 'do 1 nothing -:60-60']) + '\n')
            again = play(home, rom, f'{out}/{seed}.again', f'{out}/{seed}.idle', 1, 900, 300)
        end = values(open(f'{out}/{seed}.again', encoding='utf-8').read().split('END ')[-1]) if again == 'ended' else {}
        read = end.get('load') == 1                     # (the title writes a save at the first start already)
        print(f"seed {seed}: {how}; its save at the next start: "
              f"{'read' if read else 'NOT READ, ' + (['not asked for', '', 'none there', 'no card'][min(3, end['load'])] if 'load' in end else again)}", flush=True)
        worst |= how != 'ended' or not read
        logs.append(log)
        if not args.keep:
            os.remove(card)
            os.remove(card + '.idx')
    lines, finds = report(logs, names, elf)
    print('\n'.join(lines))
    return int(worst or finds != 0)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(dest='what', required=True)
    r = sub.add_parser('run')
    r.add_argument('build')
    r.add_argument('seeds')
    r.add_argument('--minutes', type=int, default=60)
    r.add_argument('--round', choices=('all', 'vs'), default='all')
    r.add_argument('--time', default='')
    r.add_argument('--exe')
    r.add_argument('--card')
    r.add_argument('--keep', action='store_true', help='the card stays, as SEED.img')
    q = sub.add_parser('report')
    q.add_argument('logs', nargs='+')
    q.add_argument('--elf')
    sub.add_parser('habits').add_argument('elf')
    args = p.parse_args()
    if args.what == 'run':
        return run(args)
    if args.what == 'habits':
        print(habits(args.elf)[0], end='')
        return 0
    lines, finds = report([f for pattern in args.logs for f in glob.glob(pattern)], habits(args.elf)[1] if args.elf else {}, args.elf)
    print('\n'.join(lines))
    return int(finds != 0)


if __name__ == '__main__':
    sys.exit(main())
