"""The random hand without an emulator: Hand.h is taken out of the patch and compiled with a stand-in for the console
(player.cpp), and random_hand.py reads what it wrote."""
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
import random_hand  # noqa: E402

PATCH = (HERE / 'melonds-hand.patch').read_text(encoding='utf-8')
A, B, SELECT, START, RIGHT, LEFT, UP, DOWN, R, L, X, Y = (1 << n for n in range(12))
# The place is the word at 100; in 1 the hand knows A alone, in 2 left and B together, anywhere else START.
HABITS = '''
place 100 1
at * elsewhere
do 1 start S:3-3,-:5-5
at 1 one still=5 stuck=20
do 1 ok A:2-4,-:6-9
at 2 two
do 3 both lB:2-2,-:4-4 x2-2
do 1 any ?:9-9,=A:3-3
watch deep 200>10 4
count row 104 1 100 1 1
alarm broken 108 4 ! 0 60
rise failed 10C 4
calm 110 1 7
'''


@pytest.fixture(scope='module')
def play(tmp_path_factory):
    compiler = shutil.which('g++') or shutil.which('clang++')
    if not compiler:
        pytest.skip('no C++ compiler')
    folder = tmp_path_factory.mktemp('player')
    body = PATCH.split('+++ b/src/Hand.h\n', 1)[1].split('\n')
    count = int(re.fullmatch(r'@@ -0,0 \+1,(\d+) @@', body[0])[1])
    (folder / 'Hand.h').write_text('\n'.join(line[1:] for line in body[1:count + 1]) + '\n', encoding='utf-8')
    exe = folder / 'player.exe'
    subprocess.run([compiler, '-std=c++17', '-O1', '-I', str(folder), '-o', str(exe), str(HERE / 'player.cpp')], check=True)

    def run(path, events, habits=HABITS, seed=7, end=6000, fine=True):
        (path / 'habits.txt').write_text(habits)
        env = dict(os.environ, MELONDS_HAND=str(seed), MELONDS_HAND_HABITS=str(path / 'habits.txt'), MELONDS_HAND_LOG=str(path / 'one.log'),
                   MELONDS_HAND_END=str(end))
        done = subprocess.run([str(exe)], input='\n'.join([*events, f'{end + 10} end']) + '\n', text=True, env=env, capture_output=True)
        assert (done.returncode == 0) == fine
        return [tuple(map(int, line.split())) for line in done.stdout.splitlines()], (path / 'one.log').read_text()
    return run


def finds(log):
    return [(m[1], int(m[2]), int(m[3])) for m in map(random_hand.FIND.match, log.splitlines()) if m]


def test_each_place_has_its_habits(play, tmp_path):
    keys, log = play(tmp_path, ['1 set 100 1', '2000 set 100 2', '4000 set 100 9'])
    held = lambda a, b: {k for r, k in keys if a <= r < b} - {0}
    assert held(120, 2000) == {A} and held(4000, 6000) == {START}
    both = held(2000, 4000)
    assert LEFT | B in both and both - {LEFT | B} <= {w | a for w in (UP, DOWN, LEFT, RIGHT, UP | LEFT, UP | RIGHT, DOWN | LEFT, DOWN | RIGHT) for a in (0, A)}
    assert re.findall(r'^PLACE (\d+) from', log, re.M) == ['1', '2', '9'] and [f[0] for f in finds(log)] == ['stuck']
    # As long as a step says: A for 2 to 4 refreshes, then nothing for 6 to 9.
    turns = [(b - a, k) for (a, k), (b, _) in zip(keys, keys[1:]) if 200 < a < 1900]
    assert {n for n, k in turns if k == A} == {2, 3, 4} and {n for n, k in turns if not k} == {6, 7, 8, 9}


def test_a_seed_is_a_run(play, tmp_path):
    events = ['1 set 100 2']
    first, second, other = (play(tmp_path, events, seed=s) for s in (7, 7, 8))
    assert first == second and first[0] != other[0]


def test_what_ends_a_run_and_what_does_not(play, tmp_path):
    keys, log = play(tmp_path, ['1 set 100 9', '1 set 10C 3', '500 set 10C 4', '600 set 10C 2', '700 set 10C 5', '900 set 108 2A', '950 set 10C 9'])
    # What stood there when it began is no news, and what falls neither. An alarm lets the run go on for as long as it says.
    assert finds(log) == [('failed', 4, 501), ('failed', 5, 701), ('broken', 42, 901), ('failed', 9, 951)]
    assert re.search(r'^END refresh=961 ', log, re.M) and max(r for r, _ in keys) <= 961
    assert len(list(tmp_path.glob('one.log.*.failed.raw'))) == 3 and (tmp_path / 'one.log.000901.broken.raw').stat().st_size == 256 * 384 * 4


def test_a_counter_that_never_rests_is_told_now_and_then(play, tmp_path):
    _, log = play(tmp_path, ['1 set 100 9'] + [f'{200 + 2 * n} set 10C {n:X}' for n in range(1, 101)])
    assert [v for _, v, _ in finds(log)] == [1, 2, 3, 4, 5, 8, 16, 32, 64]


def test_who_raised_a_counter(play, tmp_path):
    # 2001004 lies behind an ARM call, 2001013 and 200101D behind Thumb ones; 2001020 and 2001021 behind none.
    events = ['1 set 100 9', '1 set 2001000 EB000010', '1 set 200100C F0000000', '1 set 2001010 F800', '1 set 2001018 47980000',
              '1 set 2300000 2001004', '1 set 2300008 2001020', '1 set 230000C 2001013', '1 set 2300010 2001021', '1 set 2300018 200101D',
              '150 registers 2000ABC 2000DEF 2300000', '200 store 2000500 1', '300 set 2300000 0', '400 store 2000500 2']
    _, log = play(tmp_path, events, habits=HABITS + 'rise told 2000500 4\n')
    assert re.findall(r'^FIND told .* by=(\S+) ', log, re.M) == ['02000ABC,02000DEF,02001004,02001013,0200101D', '02000ABC,02000DEF,02001013,0200101D']
    # And one that nobody raised: the emulator read another's cache line.
    _, log = play(tmp_path, [*events, '500 set 2000500 22F0000', '510 set 2000500 2'], habits=HABITS + 'rise told 2000500 4\n')
    assert len(re.findall(r'^FIND told ', log, re.M)) == 2


def test_what_a_function_costs(play, tmp_path):
    # Into it at 1000, a deeper call of its own (another stack), out of it; twice in one refresh, and once more later.
    call = lambda refresh, start, took: [f'{refresh} registers 2004000 2005001 2300000', f'{refresh} step . {start:X}',
                                        f'{refresh} registers 2005000 2006000 22FFF00', f'{refresh} step . {start + 1:X}',
                                        f'{refresh} registers 2005000 0 2300000', f'{refresh} step . {start + took:X}']
    _, log = play(tmp_path, ['1 set 100 9', *call(200, 1000, 50), *call(200, 1100, 70), *call(300, 2000, 90)], habits=HABITS + 'time thing 2004000\n')
    assert re.findall(r'^TIME (.*)$', log, re.M) == ['thing refresh=600 place=9 calls=3 cycles=210 longest=90 busiest=120']
    _, log = play(tmp_path, ['1 set 100 9', '1 set 200 2000300', '1 set 2000310 4D2', *call(200, 1000, 50)], habits=HABITS + 'log thing 2004000 +\n')
    assert re.findall(r'^(?:CALL|BACK|TIME) .*$', log, re.M) == [
        'CALL thing refresh=200 clock=1000 r0=00000000 r1=00000000 r2=00000000 r3=00000000 lr=02005001 deep=1234', 'BACK thing clock=1050 took=50 r0=00000000']


def test_what_the_report_says_of_it(tmp_path):
    (tmp_path / 'one.log').write_text('PLACE 9 from=1 refresh=120 step=0 stayed=120\n'
                                      'TIME thing refresh=600 place=9 calls=3 cycles=210 longest=90 busiest=120\nEND refresh=6000 step=9 place=9\n')
    assert 'thing in VSMode: 3 calls, 35 ticks each, at most 45, 60 in one refresh, 0.02 a refresh' in random_hand.report([str(tmp_path / 'one.log')], {9: 'VSMode'})[0]


def test_a_word_read_wrongly_once_is_no_news(play, tmp_path):
    events = ['1 set 100 9', '1 set 10C 3']
    for refresh, address, wrong, right in ((500, '10C', '1FFB851', '3'), (600, '10C', '0', '3'), (700, '100', 'ED', '9'), (803, '108', '7', '0'), (900, '104', '99', '0')):
        events += [f'{refresh} set {address} {wrong}', f'{refresh + 1} set {address} {right}']
    _, log = play(tmp_path, events)
    assert not finds(log) and re.findall(r'^PLACE (\d+) from', log, re.M) == ['9'] and '153' not in (tmp_path / 'one.log.count').read_text()


def test_a_picture_that_stands_still_and_a_place_that_is_not_left(play, tmp_path):
    _, log = play(tmp_path, ['1 set 100 1', '300 picture 5', '1000 picture 0', '1100 picture 6', '1101 set 110 7', '1600 set 110 0', '1650 picture 0'])
    # Five seconds of one picture, but for a pause, and twenty in one place.
    assert [(n, v) for n, v, _ in finds(log)] == [('still', 5), ('stuck', 20)]
    assert finds(log)[0][2] == 600 and 1320 <= finds(log)[1][2] <= 1380


def test_what_it_watches_and_counts(play, tmp_path):
    events = ['1 set 100 1', '1 set 200 2000300', '1 set 2000310 4D2', '130 set 104 3', '400 set 104 4', '700 set 100 2', '800 set 104 5', '900 set 200 7',
              '1000 set 100 1', '150 sound 4 2100000', '4000 sound 4 0', '200 sound 5 2200000', '2000 sound 5 2300000']
    _, log = play(tmp_path, events)
    places = [random_hand.values(m[6]) for m in map(random_hand.PLACE.match, log.splitlines()) if m]
    assert [v['deep'] for v in places] == [1234, 1234, 0xFFFFFFFF]              # a pointer that is none is said to be none
    rows = {tuple(map(str, line.split()[:3])) for line in (tmp_path / 'one.log.count').read_text().splitlines()}
    assert rows == {('1', 'row', '0'), ('1', 'row', '3'), ('1', 'row', '4'), ('1', 'row', '5')}
    # The sound that nobody ends, and not the one that is another's by then.
    assert [(m[1], m[2]) for m in map(random_hand.SOUND.match, log.splitlines()) if m] == [('4', '02100000'), ('5', '02300000')]


@pytest.mark.parametrize('line', ['do 1 wrong Q:1-2', 'do 1 wrong A', 'do 1 wrong A:5-2', 'at 3 three quiet=5', 'nothing 1 2'])
def test_a_habit_it_does_not_know_is_no_run(play, tmp_path, line):
    assert play(tmp_path, [], habits=HABITS + line + '\n', fine=False)[1] == f'BAD HABIT {line}\n'


def test_the_report(tmp_path, monkeypatch):
    heap = lambda n, size: f'PLACE {n} from=0 refresh={{}} step=1 stayed=5 top={size}\n'
    lines = [heap(7, 60001), heap(9, 40001)] + [x for k in range(6) for x in (heap(7, 50001 - 2000 * k), heap(9, 40001 - 3000 * (k % 3)))]
    log = ''.join(line.format(1000 + 10 * n) for n, line in enumerate(lines))
    log += 'FIND failed value=2 refresh=1500 step=33 place=9 by=02000010,02000014,02000021 top=1\nFIND failed value=3 refresh=1600 step=35 place=9 top=1\n'
    log += ''.join(f'WATCH refresh={r} step=1 place=9 playing={p} bgm=44 streamed={n}\n' for r, p, n in (
        (1800, 1, 5), (2400, 1, 9), (3000, 1, 9), (3600, 0, 9), (4200, 0, 9)))
    log += 'SOUND channel=4 source=02100000 since=150 refresh=2900 place=7 control=88000000\nEND refresh=7180 step=300 place=7 top=1\n'
    (tmp_path / '5.log').write_text(log)
    (tmp_path / '5.log.count').write_text('7 row 0 10\n7 row 2 1\n')
    lines, found = random_hand.report([str(tmp_path / '5.log')], {7: 'ModeSelect', 9: 'VSMode', 1: 'Title'})
    text = '\n'.join(lines)
    assert text.startswith('1 sessions (1 to their end), 0.0 hours of the console, 300 deeds, 14 scenes, 2 of 3 kinds') and 'never seen: Title' in text
    assert 'row: 2 values, 0 2' in text and 'channel 4 plays 02100000' in text
    assert text.count('without new data') == 1 and '5.log: music 44 plays without new data at refresh 3000 in VSMode' in text
    # The best that any scene has at its start, in the middle of the session and at its end.
    assert text.count('SHRINKS') == 1 and '5.log: 48000 bytes at refresh 1040, not more than 44000 from 1080 on' in text
    steady = log.replace('top=42001', 'top=48001')
    (tmp_path / '6.log').write_text(steady)
    assert 'SHRINKS' not in '\n'.join(random_hand.report([str(tmp_path / '6.log')], {})[0])
    assert 'FIND failed in VSMode, 2 times; first: 5.log, value 2, refresh 1500, step 33' in text and found == 4
    names = {0x02000010: 'store', 0x02000012: 'store', 0x0200001E: 'caller'}
    monkeypatch.setattr(subprocess, 'run', lambda args, input, **_: subprocess.CompletedProcess(
        args, 0, ''.join(f'{names[int(a, 16)]}\nfile.c:{int(a, 16) & 0xFF}\n' for a in input.split())))
    assert '    1x by store file.c:16 < caller file.c:30' in random_hand.report([str(tmp_path / '5.log')], {}, 'some.elf')[0]


def test_the_patch_and_the_script_speak_of_the_same_things(monkeypatch):
    words = {w: (0x02000000 + 16 * n, 4) for n, w in enumerate(
        ['gSCManagerSceneData', 'gSCManagerBattleState', 'gSYTaskmanGeneralHeap', '__malloc_av_', 'gNdsP4PlayerContent', 'gNdsTestFailCount',
         'gNdsMenuShellDeniedCount', *random_hand.WATCHES.values(), *(a[0] for a in random_hand.ALARMS.values()), *(r for rows in random_hand.ROWS.values() for r in rows)])}
    monkeypatch.setattr(random_hand, 'symbols', lambda elf: words)
    monkeypatch.setattr(random_hand, 'ask', lambda elf, questions: {name: n for n, name in enumerate(questions)})
    for versus in (False, True):
        text, names = random_hand.habits('some.elf', versus)
        assert set(names.values()) == set(random_hand.SCENES)
        assert {line.split()[0] for line in text.splitlines() if line.strip() and line[0] != '#'} <= set(re.findall(r'^\+//   (\w+) ', PATCH, re.M))
        assert 'rise gNdsTestFailCount ' in text and 'rise gNdsMenuShellDeniedCount' not in text
    assert set(re.findall(r'"(MELONDS_\w+)"', PATCH)) == {'MELONDS_HAND', 'MELONDS_HAND_HABITS', 'MELONDS_HAND_LOG', 'MELONDS_HAND_END', 'MELONDS_RTC'}
