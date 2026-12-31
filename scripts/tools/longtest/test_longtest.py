"""The long tests' own logic: what a log line means, what counts as bad, and that the release's plan leaves nobody out."""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import modes
import release_test
import watching


class NoProgram:
    def name(self, address):
        return f'{address:#x}'

    def way(self, words):
        return [f'{w:#x}' for w in words]


def log(*lines):
    return [watching.Event(x) for x in lines]


BATTLE = '900 trap battle pc=020d5198 lr=020e0001 scene=52 stage=3 map=6 frames={} now=1100 since=100 ticks=990 late=0'
# The player, an ally, an enemy, and a slot without a fighter that still has an earlier stage's enemy.
BATTLE += ''.join(f' kind{i}={kind} enemy{i}={enemy} took{i}={took}' for i, (kind, enemy, took) in enumerate(
    ((0, 0, 50), (1, 0, 9), (1, 1, 30), (2, 1, 14))))


def test_a_line_of_the_log():
    e = watching.Event('7 trap fault pc=01fffb64 lr=02000010 scene=22 stage=0 r0=00000001 r1=00000002 r2=00000003 '
                       'r3=00000004 mode=1f sp=02ff0000 ra=02001235 stack 02001235 00000000')
    assert (e.frame, e.what, e.at['scene'], e.at['lr'], e.at['mode']) == (7, 'fault', 22, 0x2000010, 0x1f)
    assert e.stack == [0x2001235, 0]
    assert 'system mode' in e.where(NoProgram()) and '0x2000008' in e.where(NoProgram())
    e = watching.Event('3600 took2 14 picture=3500 low=100000')
    assert (e.what, e.value, e.at) == ('took2', 14, {'picture': 3500, 'low': 100000})
    assert watching.Event('0 unlaid refused').what == 'unlaid refused'


def test_what_is_bad():
    program = NoProgram()
    assert modes.bad_of(program, log(BATTLE.format(990), '1 chip 0'), True) == []
    assert modes.bad_of(program, log(BATTLE.format(500)), True) == ['slow battle in scene 52 on stage 6']
    assert modes.bad_of(program, log('60 chip 2'), True) == ['chip 2 at 1 s']
    assert modes.bad_of(program, log('7 chip 0', '60 chip 4294967295', '61 chip 0'), True) == []
    assert modes.bad_of(program, log('60 chip 0'), False) == ['did not come to its end']
    byte = '5 bytes pc=02000108 lr=02000201 addr=06000010 val=01 was=00'
    assert modes.bad_of(program, log(byte, byte), True) == ['byte written to 6000010 by 0x2000100, called by 0x2000201']
    undrawn = '120 trap undrawn pc=020c0648 lr=020c0001 scene=52 stage=1 r0=00000003 r1=0000abcd r2=00000002 stack 00000000'
    assert modes.bad_of(program, log(undrawn), True) == \
        ['undrawn list at 2 s in scene 52 stage 1: owner 3, list abcd, reason 2']


def test_a_stage_where_nobody_can_be_hit_is_bad():
    """Giant Donkey Kong in the release of 25 December 2026: hardly an attack hit him, and the campaigns came through."""
    def fought(stage, took, scene=52):
        return BATTLE.format(990).replace('took2=30', f'took2={took}').replace('stage=3', f'stage={stage}').replace(
            'scene=52', f'scene={scene}')
    assert modes.hurt(log(fought(6, 8))[0]) == [8]
    assert modes.bad_of(NoProgram(), log(fought(5, 12), fought(6, 0)), True) == ['no enemy took a point on stage 6']
    # A defeat may happen; two may not, but against a team or Master Hand. And a board has nobody to hit.
    assert modes.bad_of(NoProgram(), log(fought(6, 0), fought(6, 8), fought(3, 0, scene=53)), True) == []
    assert modes.bad_of(NoProgram(), log(*[fought(6, 8)] * 3, *[fought(12, 8)] * 3, *[fought(13, 99)] * 4), True) == ['stage 6 was fought 3 times']


def test_when_a_mode_is_over():
    def way(*scenes):
        return log(*(f'{i} trap scene pc=020e0f14 lr=020e0001 now={now} from={was} stage=0 heap=5000000'
                     for i, (was, now) in enumerate(zip(scenes, scenes[1:]))))
    over = modes.mode('camp:v0')[2]
    assert not over(way(52, 51, 48, 56)) and over(way(52, 51, 48, 56, 55))
    over = modes.mode('bonus1:c20')[2]
    assert not over(way(19, 53)) and over(way(19, 53, 19))


def test_the_plan_leaves_nobody_out():
    jobs = release_test.jobs_of('W', 'N', 'G', 'P', 'O/0123456789ab')
    names = [name for _, name, _ in jobs]
    assert len(set(names)) == len(names) and not any(c in ''.join(names) for c in ':/\\ ')
    told = {' '.join(command) for _, _, command in jobs}
    for f, _ in release_test.FIGHTERS:
        for mode in ('camp', 'bonus1', 'bonus2'):
            assert any(f' {mode}:{f} ' in x for x in told), (mode, f)
    portraits = {*range(12), 13, *(64 + i for i in release_test.ADDED)}          # 12 is Master Hand
    trained = {tuple(map(int, x.split(' train:')[1].split(' ')[0].split(':'))) for x in told if ' train:' in x}
    assert {k for k, _, _ in trained} == portraits == {k for _, k, _ in trained}
    assert {g for _, _, g in trained} == set(release_test.STAGES)
    assert {int(r.split(':')[1]) for r, _ in release_test.MATCHES} == set(release_test.STAGES)


def test_a_match_is_judged_by_its_numbers():
    command = ['bench.py', '--frames', '3600']
    line = 'x n 3251 vbi1-5 {} {} 0 0 1  gNdsNativeFailureLabCount={} gNdsTaskmanGeneralHeapFreeMin=99000 [60s]'
    hits = [' ' + release_test.TOOK.format(i, j) + '=' for i in range(4) for j in range(4) if i != j]
    unhurt = line + ''.join(x + ('0' if 'players[2].' in x else '40') for x in hits)
    line += ''.join(x + '40' for x in hits)
    assert release_test.judge('gate', command, 0, line.format(3600, 4, 0))[0]
    clean, said = release_test.judge('gate', command, 0, unhurt.format(3600, 4, 0))
    assert not clean and 'hurt by the others [120, 120, 0, 120]' in said
    assert not release_test.judge('gate', command, 0, line.format(3600, 4, 1))[0]
    assert not release_test.judge('gate', command, 0, line.format(100, 1700, 0))[0]
    for late, held in ((36, 'P99 held'), (37, 'P97 held'), (108, 'P97 held'), (180, 'P95 held'), (181, 'MISSES P95')):
        clean, said = release_test.judge('gate', command, 0, line.format(3600 - late, late - 1, 0))
        assert held in said and clean == (held != 'MISSES P95')
    assert not release_test.judge('gate', command, 0, line.format(2000, 4, 0))[0]
    assert not release_test.judge('gate', command, 1, 'TIMEOUT')[0]
    assert not release_test.judge('camp', [], 1, '')[0]
