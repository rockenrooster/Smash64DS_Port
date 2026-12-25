"""The checkers of melonds-gpucheck.patch without an emulator: GXCheck.h is taken out of the patch and compiled with stand-ins
(player.cpp), gets made-up commands, polygons and pictures, and gpucheck.py reads what it wrote."""
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
import gpucheck  # noqa: E402

PATCH = (HERE / 'melonds-gpucheck.patch').read_text(encoding='utf-8')
STOP = (HERE / 'melonds-gpustop.patch').read_text(encoding='utf-8')
MODE, PUSH, POP, STORE, RESTORE, MOVE = 0x10, 0x11, 0x12, 0x13, 0x14, 0x1C
COLOUR, TEXCOORD, CORNER16, CORNER, RELATIVE = 0x20, 0x22, 0x23, 0x24, 0x28
ATTRIBUTES, TEXTURE, BEGIN, END, SWAP, VIEWPORT = 0x29, 0x2A, 0x40, 0x41, 0x50, 0x60


def header():
    body = PATCH.split('+++ b/src/GXCheck.h\n', 1)[1].split('\n')
    count = int(re.fullmatch(r'@@ -0,0 \+1,(\d+) @@', body[0])[1])
    assert all(line.startswith('+') for line in body[1:count + 1])
    return '\n'.join(line[1:] for line in body[1:count + 1]) + '\n'


@pytest.fixture(scope='module')
def play(tmp_path_factory):
    compiler = shutil.which('g++') or shutil.which('clang++')
    if not compiler:
        pytest.skip('no C++ compiler')
    folder = tmp_path_factory.mktemp('player')
    (folder / 'GXCheck.h').write_text(header(), encoding='utf-8')
    exe = folder / 'player.exe'
    subprocess.run([compiler, '-std=c++17', '-O1', '-I', str(folder), '-o', str(exe), str(HERE / 'player.cpp')], check=True)

    def run(out, lines):
        env = dict(os.environ, MELONDS_GXCHECK_SCENE='100', MELONDS_GXCHECK_PICTURE='200',
                   **{f'MELONDS_GXCHECK_{c.upper()}': f'{out}.{c}' for c in gpucheck.CHECKS})
        subprocess.run([str(exe)], input='\n'.join(lines) + '\n', text=True, env=env, check=True)
    return run


def word(*commands):
    return sum(c << 8 * i for i, c in enumerate(commands))


def transfer(words, at=0x02100000):
    return f'transfer {at:x} ' + ' '.join(f'{w:x}' for w in words)


def store(*words):
    return 'store 2001000 ' + ' '.join(f'{w:x}' for w in words)


def port(command, value=0):
    return f'port 2001000 {command:x} {value:x}'


STATE = [word(COLOUR, ATTRIBUTES, TEXTURE, TEXCOORD), 0x7FFF, 0x001F0080, 3 << 26, 0]
START = STATE + [BEGIN, 0]
WHOLE = [CORNER16, 0x10001000, 0x1000]
TRIANGLE = START + 3 * WHOLE
ELSEWHERE = 0x02200000

# Lines for the player, and the rules that they break: these and no others.
CASES = [
    ([transfer(TRIANGLE + [END, 0, SWAP, 0])], ''),
    ([transfer([word(COLOUR, PUSH), 5, 0, COLOUR, 0])], ''),
    ([store(COLOUR, 0), port(COLOUR), port(MOVE, 1), port(MOVE, 2), port(MOVE, 3)], ''),
    ([transfer([word(COLOUR, PUSH), 5, COLOUR, 0])], 'fault PACKED_WORD_ENDS_WITHOUT_A_PARAMETER'),
    ([transfer([PUSH, COLOUR, 0])], 'fault SINGLE_COMMAND_WITHOUT_A_PARAMETER'),
    ([transfer([word(0, COLOUR), 5])], 'fault NOP_BELOW_A_COMMAND'),
    ([transfer([0x55, 0])], 'fault UNDEFINED_COMMAND'),
    ([transfer([MOVE, 1, 2]), transfer([3], ELSEWHERE)], 'fault TRANSFER_ENDS_INSIDE_A_COMMAND'),
    ([port(MOVE, 1), transfer([COLOUR, 0])], 'fault PACKED_WORD_INSIDE_A_PORT_COMMAND'),
    ([transfer([MOVE, 1, 2]), port(COLOUR)], 'fault PORT_WRITE_INSIDE_A_PACKED_WORD'),
    (['busy 1', port(COLOUR)], 'fault PORT_WRITE_DURING_A_TRANSFER'),
    (['busy 1', store(COLOUR, 0)], 'fault PROCESSOR_WRITES_DURING_A_TRANSFER'),
    ([port(MOVE, 1), port(COLOUR)], 'fault PORT_COMMAND_CUT_SHORT'),
    ([transfer(STATE + [CORNER, 0])], 'fault CORNER_WITHOUT_BEGIN'),
    ([transfer(TRIANGLE + [END, 0, CORNER, 0])], 'fault CORNER_BEHIND_END'),
    ([transfer(START + WHOLE + [BEGIN, 0])], 'fault BEGIN_BEHIND_AN_UNFINISHED_POLYGON'),
    ([transfer(START + WHOLE + [END, 0])], 'fault END_BEHIND_AN_UNFINISHED_POLYGON'),
    ([transfer(START + WHOLE + [SWAP, 0])], 'fault SWAP_BEHIND_AN_UNFINISHED_POLYGON'),
    ([transfer([word(PUSH, PUSH, COLOUR), 0])], 'fault STACK_OVERFLOW'),
    ([transfer([POP, 1])], 'fault STACK_UNDERFLOW'),
    ([transfer([MODE, 2, STORE, 31])], 'fault MATRIX_PLACE_31'),
    (['status 8000', transfer([COLOUR, 0])], 'fault GXSTAT_REPORTS_A_STACK_ERROR'),
    ([transfer([COLOUR, 5, 0])], 'note A_0_FOR_A_COMMAND_WORD_BEHIND'),
    ([store(COLOUR, 0, COLOUR, 0)], 'note TWO_COMMAND_WORDS_IN_ONE_OPCODE'),
    ([transfer([SWAP, 0, COLOUR, 0])], 'note BEHIND_SWAP_IN_THE_SAME_TRANSFER'),
    ([transfer(START + WHOLE + [ATTRIBUTES, 0] + 2 * WHOLE)], 'note BETWEEN_THE_CORNERS_OF_A_POLYGON'),
    ([transfer(TRIANGLE + [VIEWPORT, 0])], 'note BETWEEN_BEGIN_AND_END'),
    ([transfer([MODE, 2, PUSH, 0, STORE, 0])], 'note STORES_OVER_A_PUSHED_MATRIX'),
    ([transfer([MODE, 2, RESTORE, 5])], 'note RESTORES_A_PLACE_NOT_STORED_SINCE_THE_SWAP'),
    ([transfer(TRIANGLE), transfer(STATE + [RELATIVE, 0], ELSEWHERE)], 'note RELATIVE_CORNER_FIRST_IN_ITS_TRANSFER'),
    ([transfer(START + [RELATIVE, 0])], 'note RELATIVE_CORNER_BEFORE_A_WHOLE_ONE, note RELATIVE_CORNER_FIRST_IN_ITS_TRANSFER'),
    ([transfer(START), transfer(3 * WHOLE, ELSEWHERE)], ', '.join(
        f'note {what}_FROM_THE_TRANSFER_BEFORE' for what in ('TEXCOORD', 'COLOUR', 'TEXTURE', 'ATTRIBUTES'))),
    ([transfer(START + [BEGIN, 0])], 'note BEGIN_WITHOUT_CORNERS'),
    ([transfer(TRIANGLE + [SWAP, 0])], 'note SWAP_WITHOUT_END'),
    ([transfer([MODE, 2, PUSH, 0, SWAP, 0])], 'note STACK_NOT_BALANCED_AT_SWAP'),
]


def rules(text):
    return set(filter(None, text.split(', ')))


@pytest.mark.parametrize('lines, broken', CASES, ids=[b.split(',')[0] or f'clean {i}' for i, (_, b) in enumerate(CASES)])
def test_each_rule_is_seen_and_nothing_else(play, tmp_path, lines, broken):
    play(tmp_path / 'one', [*lines, 'sum'])
    rows = re.findall(r'^row n=\d+ .*? ((?:fault|note) \w+)', (tmp_path / 'one.words.sum').read_text(), re.M)
    assert set(rows) == rules(broken)
    _, faults = gpucheck.words(tmp_path / 'one.words.sum')
    assert bool(faults) == ('fault' in broken)


def test_every_rule_has_a_case():
    assert set(re.findall(r'"((?:fault|note) [A-Z0-9_]+)', header())) == set().union(*(rules(b) for _, b in CASES))


def test_the_report_names_the_writer(play, tmp_path, monkeypatch):
    bad = [word(COLOUR, END), 5, *[COLOUR, 0] * 10]
    play(tmp_path / 'one', ['stored 2100000 2001234 2005678', transfer(bad), 'stored 2200000 0 7', transfer(bad, ELSEWHERE), 'sum'])
    monkeypatch.setattr(gpucheck, 'symbols', lambda elf: [(0x02001000, 'T', 'drawTheHat'), (0x02002000, 'T', 'other')])
    lines, faults = gpucheck.words(tmp_path / 'one.words.sum', 'some.elf')
    assert faults == 2 and lines[-1] == '2 faults'
    assert lines[0].startswith('to frame 1 picture 0: words 44 (by the processor 0), port writes 0, transfers 2')
    assert lines[1].endswith('made at most 12 queue entries')
    play(tmp_path / 'two', [store(*[COLOUR, 0] * 200), transfer([word(PUSH, POP), 1] * 100), store(*[COLOUR, 0] * 200), 'sum'])
    assert gpucheck.words(tmp_path / 'two.words.sum')[0][1].endswith('made at most 112 queue entries')
    assert 'drawTheHat 1' in lines[2] and 'the ARM7 (a file from the card) 1' in lines[2]
    around = (tmp_path / 'one.words').read_text()
    assert re.search(r'^     Dc 00004120 at 02100000 pc=02001234 lr=02005678 transfer 1\n.*\n   > Dc 00000020 at 02100008 ', around, re.M)


def test_a_word_of_the_processor_while_the_other_one_transfers(play, tmp_path):
    play(tmp_path / 'one', ['sound', store(COLOUR, 0), 'sum'])
    assert (tmp_path / 'one.words.sum').read_text().startswith('to frame 1 picture 0: words 2 (by the processor 2)')


def test_the_sum_is_written_as_the_frames_pass(play, tmp_path):
    play(tmp_path / 'one', ['frame 10', transfer([COLOUR, 0]), 'frame 200', transfer([COLOUR, 0, COLOUR, 0])])
    total = tmp_path / 'one.words.sum'
    assert total.read_text().startswith('to frame 200 picture 0: words 2 ') and gpucheck.frame(total) == 200
    total.write_text(total.read_text()[:-10])
    with pytest.raises(SystemExit, match='cut off'):
        gpucheck.words(total)


def texture(width, height, form, at=0, clear=0):
    return {8: 0, 16: 1, 32: 2, 64: 3}[width] << 20 | {8: 0, 16: 1, 32: 2, 64: 3}[height] << 23 | form << 26 | clear << 29 | at >> 3


def fill(at, data):
    return f'texel {at:x} ' + ' '.join(f'{b:x}' for b in data)


def test_a_texture_is_written_once_and_read_again(play, tmp_path):
    data, colours = [(i * 7) & 255 for i in range(32)], [i * 0x842 & 0x7FFF for i in range(16)]
    small = texture(8, 8, 3, 0x1000, clear=1)
    play(tmp_path / 'one', [
        'scene 16', fill(0x1000, data), f'colour 230 ' + ' '.join(f'{c:x}' for c in colours),
        f'polygon {small:x} 23 1f0080', f'polygon {small:x} 23 1f0080', 'picture 0 0', 'frame 2',
        f'polygon {small:x} 23 1f0080', f'polygon {texture(8, 8, 4, 0x1000):x} 0 1f0080', 'shown 0', 'picture 0 0', 'frame 3',
        'shown 1', f'polygon {texture(8, 8, 4, 0x1000):x} 0 1f0080', f'polygon {texture(8, 8, 7):x} 0 1f0080 1', 'picture 0 0'])
    found = gpucheck.read_textures(tmp_path / 'one.textures')
    assert [(t['number'], t['frame'], t['format'], t['scene']) for t in found] == [(0, 1, 3, 0x16), (1, 3, 4, 0x16)]
    assert found[0]['texels'] == bytes(data) and list(found[0]['colours'][:16]) == colours
    index = [v for b in data for v in (b & 15, b >> 4)]
    level = lambda c: tuple((c >> s & 31) * 255 // 31 for s in (0, 5, 10))
    assert gpucheck.pixels(found[0], (1, 2, 3)) == [level(colours[i]) if i else (1, 2, 3) for i in index]


@pytest.mark.parametrize('form, texel, colour, expected', [
    (1, 0x1F | 7 << 5, 0x001F, (255, 0, 0)), (1, 0, 0x001F, (0, 0, 62)),
    (6, 7 | 31 << 3, 0x03E0, (0, 255, 0)), (6, 0, 0x03E0, (0, 0, 62)), (7, 0x7C, None, (0, 0, 62)), (7, 0xFC, None, (0, 255 * 7 // 31 * 0 + 57, 255))])
def test_the_other_kinds_of_texels(form, texel, colour, expected):
    size = 2 if form == 7 else 1
    texels = bytes(b for _ in range(64) for b in ((texel, texel) if size == 2 else (texel,)))
    t = {'width': 8, 'height': 8, 'format': form, 'param': 0, 'colours': [colour or 0] * 256, 'texels': texels}
    if form == 7:
        value = texel | texel << 8
        expected = tuple((value >> s & 31) * 255 // 31 for s in (0, 5, 10)) if value & 0x8000 else expected
    assert gpucheck.pixels(t, (0, 0, 62)) == [expected] * 64


def blob(width, height):
    """A soft spot a little off the middle, in 16 greys."""
    return [max(0, min(15, int(17 - ((x - width * .55) ** 2 * 2 + (y - height * .45) ** 2) ** .5 * 17 / (width * .8))))
            for y in range(height) for x in range(width)]


def test_compare_and_half_width(play, tmp_path):
    values = blob(16, 32)
    data = [values[i] | values[i + 1] << 4 for i in range(0, len(values), 2)]
    greys = 'colour 0 ' + ' '.join(f'{i * 2 * 0x421:x}' for i in range(16))
    lines = [fill(0, data), greys, f'polygon {texture(16, 32, 3):x} 0 0', 'picture 0 0']
    play(tmp_path / 'old', lines)
    play(tmp_path / 'new', lines + [f'polygon {texture(32, 16, 3):x} 0 0', 'picture 0 0'])
    old, new = (gpucheck.read_textures(tmp_path / f'{n}.textures') for n in ('old', 'new'))
    only, gone = gpucheck.compare(old, new)
    assert [(t['width'], t['height']) for t in only] == [(32, 16)] and gone == 0
    assert [(t['width'], t['height']) for _, t in gpucheck.halves(new)] == [(32, 16)]
    pytest.importorskip('PIL')
    from PIL import Image
    gpucheck.sheet(new, tmp_path / 'sheet.png')
    grey = values[16 * 14 + 8] * 2 * 255 // 31
    assert Image.open(tmp_path / 'sheet.png').getpixel((2 * 8, 11 + 2 * 14)) == (grey, grey, grey)


def test_half_width_above_the_rows_of_a_neighbour():
    values, state = blob(16, 32), 1
    for _ in range(32 * 48):
        state = state * 1103515245 + 12345 & 0x7FFFFFFF
        values.append(state >> 16 & 15)
    t = {'width': 32, 'height': 64, 'format': 3, 'param': 0, 'colours': [i * 2 * 0x421 for i in range(16)] + [0] * 240,
         'texels': bytes(values[i] | values[i + 1] << 4 for i in range(0, 32 * 64, 2))}
    assert len(gpucheck.halves([t])) == 1
    assert gpucheck.halves([dict(t, height=32, texels=t['texels'][16 * 16:16 * 48])]) == []     # the neighbour alone


def test_polygons_without_a_bank(play, tmp_path):
    bad_texels, bad_colours, good = texture(8, 8, 3, 0x20000), texture(8, 8, 3), texture(8, 8, 7)
    three = [f'polygon {bad_texels:x} 0 0', f'polygon {bad_colours:x} 0 0', f'polygon {good:x} 0 0']
    play(tmp_path / 'one', ['map 1 fe', *three, 'picture 0 0', 'frame 2', *three[:1], 'picture 0 0', 'frame 3', 'shown 0', *three, 'picture 0 0', 'frame 700', 'picture 0 0'])
    lines, shown = gpucheck.banks(tmp_path / 'one.banks')
    assert shown == 3
    assert lines == [f'texels scene 0000 param {bad_texels:08X} palette 0000: 2 polygons, frames 1 to 2',
                     f'palette scene 0000 param {bad_colours:08X} palette 0000: 1 polygons, frames 1 to 1',
                     '3 shown polygons without a bank, 2 kinds; 2 under a held or dark picture']
    play(tmp_path / 'two', [*three, 'picture 0 0', 'frame 700', 'picture 0 0'])
    assert gpucheck.banks(tmp_path / 'two.banks')[1] == 0


def test_the_alpha_test_by_scene(play, tmp_path):
    play(tmp_path / 'one', ['scene 1618', 'picture 1 0', 'frame 90', 'scene 1816', 'picture 5 7', 'frame 95', 'picture 1 7'])
    assert gpucheck.alpha(tmp_path / 'one.alpha') == [
        'scene 22: on with reference 7, 1 times',
        'frame 90 scene 22 from 24: its picture 1 goes up with the test ON, reference 7, 0 polygons']
    play(tmp_path / 'two', ['picture 1 7', 'frame 9', 'picture 5 0'])
    assert 'on, below 0' in (tmp_path / 'two.alpha').read_text()
    assert gpucheck.alpha(tmp_path / 'two.alpha') == ['never on']


def test_a_tile_larger_than_its_image(tmp_path):
    (tmp_path / 'src/nds').mkdir(parents=True)
    tile = lambda size, a, b: f'ndsRendererRecordSetTile{size}(state, 0x{a:08x}u, 0x{b:08x}u);\n'
    image = 5 << 14 | 1 << 8 | 5 << 4                   # 32x32, mirrored across
    (tmp_path / 'src/nds/a.generated.inc').write_text(
        tile('', 0xF5700000, image) + tile('Size', 0xF2000000, 63 << 14 | 31 << 2) + tile('Size', 0xF2000000, 31 << 14 | 31 << 2))
    assert dict(gpucheck.tiles(tmp_path)) == {('src/nds/a.generated.inc', 'IA16', '64x32', '32x32', 'mirror / repeat'): 1}


GOES_ON = [(60, 0, 0, 9), (120, 60, 60, 9), (180, 120, 120, 22), (240, 180, 180, 22)]


@pytest.mark.parametrize('after, expected, halted', [
    # It crawls, one second of it in the next scene, and dies there.
    (['STOPS refresh=250 swaps=9 picture=190 scene=22 queue=173', 'stopped refresh=300 swaps=5 picture=191 scene=22 queue=250',
      'stopped refresh=360 swaps=5 picture=196 scene=22 queue=250', 'stopped refresh=420 swaps=0 picture=196 scene=24 queue=250',
      'HALTS THE PROCESSOR refresh=425 swaps=1 picture=196 scene=24 queue=256', 'halted refresh=480 swaps=0 picture=196 scene=24 queue=256'],
     ['STOPS at picture 190 of scene 22, refresh 250, 173 places taken', 'stopped, scene 22: 5.0 pictures a second, 191 to 196',
      'HALTS THE PROCESSOR at picture 196 of scene 24, refresh 425, 256 places taken'], True),
    # It is woken.
    (['STOPS refresh=250 swaps=9 picture=190 scene=22 queue=173', 'GOES ON refresh=264 swaps=0 picture=190 scene=22 queue=250',
      'runs refresh=300 swaps=30 picture=220 scene=22 queue=0', 'runs refresh=360 swaps=60 picture=280 scene=22 queue=0'],
     ['STOPS at picture 190 of scene 22, refresh 250, 173 places taken', 'GOES ON at picture 190 of scene 22, refresh 264, 250 places taken',
      'runs, scene 22: 59.8 pictures a second, 220 to 280'], False)])
def test_the_log_of_an_engine_that_stops(tmp_path, after, expected, halted):
    runs = [f'runs refresh={r} swaps={s} picture={p} scene={scene} queue=0' for r, s, p, scene in GOES_ON]
    (tmp_path / 'one.stop').write_text('\n'.join(runs + after) + '\n')
    assert gpucheck.stopped(tmp_path / 'one.stop') == (
        ['runs, scene 9: 59.8 pictures a second, 0 to 60', 'runs, scene 22: 59.8 pictures a second, 120 to 180'] + expected, halted)


def test_how_full_the_queue_would_have_been(tmp_path, monkeypatch):
    monkeypatch.setattr(gpucheck, 'symbols', lambda elf: [(0x02000100, 'T', 'before'), (0x02000200, 't', 'theWriter'), (0x02000300, 'B', 'data')])
    (tmp_path / 'one.queue').write_text('scene=22 places=89 pc=0200023C over=0\nscene=24 places=762 pc=02000100 over=12\n')
    assert gpucheck.queue(tmp_path / 'one.queue', 'some.elf') == (
        ['scene 22: at most 89 of 256 places, by theWriter',
         'scene 24: at most 762 of 256 places, by before; 12 WORDS WOULD HAVE HALTED THE PROCESSOR'], 12)


def test_the_stop_patch_and_the_script_speak_of_the_same_things(monkeypatch):
    monkeypatch.setattr(gpucheck, 'symbols', lambda elf: [(0x02000100, 'B', gpucheck.SCENE), (0x02000200, 'B', gpucheck.PICTURE)])
    env = gpucheck.variables('some.elf', 'C:/out/one', gpucheck.CHECKS, False, 'dead,600', 24)
    assert set(env) == set(re.findall(r'getenv\("(MELONDS_GXSTOP\w*)"\)', STOP))
    assert env['MELONDS_GXSTOP_SCENE'] == '02000100,24' and env['MELONDS_GXSTOP_COUNTER'] == '02000200'
    assert gpucheck.variables('some.elf', 'C:/out/one', (), False, 'dead,600')['MELONDS_GXSTOP_SCENE'] == '02000100'
    assert tuple(re.findall(r'^\+//       (\w+)  +\S', STOP, re.M)) == gpucheck.STOPS
    for event in ('STOPS', 'GOES ON', 'HALTS THE PROCESSOR', 'runs', 'stopped', 'halted'):
        assert f'"{event}"' in STOP


def test_the_patch_and_the_script_speak_of_the_same_variables(monkeypatch):
    monkeypatch.setattr(gpucheck, 'symbols', lambda elf: [(0x02000100, 'B', gpucheck.SCENE), (0x02000200, 'B', gpucheck.PICTURE)])
    env = gpucheck.variables('some.elf', 'C:/out/one', gpucheck.CHECKS, True)
    assert set(env) == set(re.findall(r'"(MELONDS_GXCHECK_\w+)"', header()))
    assert env['MELONDS_GXCHECK_WORDS'] == 'C:/out/one.words' and env['MELONDS_GXCHECK_SCENE'] == '02000100'
    assert f'{gpucheck.MAGIC:#010x}'.upper()[2:] in header()
    root = HERE.parents[2]
    for name in (gpucheck.SCENE, gpucheck.PICTURE):
        found = subprocess.run(['git', 'grep', '-l', '-w', name, '--', 'src', 'include'], cwd=root, capture_output=True, text=True).stdout
        assert found, f'{name} is no name of the game any more'
