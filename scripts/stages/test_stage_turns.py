"""What turns on a stage, against the source's material scripts and palettes:
kNdsRendererAdapterStageTurns (src/port/renderer_adapter_stage_packet.c), the
texels that all palettes of a material fit (nds_renderer_texture_convert.c) and
the frame that writes a run's words (renderer_adapter_stage_live.c)."""
from pathlib import Path
import random
import re
import shutil
import struct
import subprocess
import sys

import pytest

import compile_nds_stage_gx as gx
import stage_material_motion as motion

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/menus'))
from source_test_helpers import function  # noqa: E402

KIND = {'zebes': 'Zebes', 'yoster': 'Yoster', 'dreamland': 'Pupupu', 'yamabuki': 'Yamabuki',
        'inishie': 'Inishie', 'metal': 'Metal'}
MOBJ_FLAG_PALETTE = 1 << 2


def table():
    text = (ROOT / 'src/port/renderer_adapter_stage_packet.c').read_text(encoding='utf-8')
    rows = re.search(r'kNdsRendererAdapterStageTurns\[\] = \{(.*?)\n\};', text, re.S).group(1)
    out = {}
    for kind, count, turns in re.findall(r'\(u8\)nGRKind(\w+), (\d+)u, \{([\d, ]+)\}', rows):
        out[kind] = [int(n) for n in turns.split(',')]
        assert len(out[kind]) == int(count)
    return out


def shown(resources, mobj, script):
    """How many pictures or palettes a script asks for: the highest one it ever
    shows. A loop's whole length, and one more for the start."""
    sub = motion.MObjSub.read(resources[mobj[0]], mobj[1])
    player = motion.Player(resources, script, dict(sub.start))
    key = 'palette' if sub.flags & MOBJ_FLAG_PALETTE else 'picture'
    top = 0
    for _ in range(2 * motion.LONGEST_LOOP):
        player.tick()
        top = max(top, int(player.values[key]))
    return top + 1


def stage_files(name):
    """A stage's files, and its packet's materials with the script of each."""
    specs = {k: gx.stage.InputSpec(**v) if isinstance(v, dict) else v
             for k, v in gx.stage._resolve_stage(name).o2r_inputs.items()}
    resources = {s.file_id: gx.stage.load_o2r(gx.stage._paths.REPO_ROOT, s) for s in specs.values()}
    scripts = gx.material_scripts(resources, specs['stage_map'].file_id)
    packet = gx.stage.generate(gx.stage._paths.REPO_ROOT, name)
    mobjs = [(packet.assets[m.asset_index].asset_id, m.mobj_offset) for m in packet.materials]
    return resources, [(m, scripts.get(m)) for m in mobjs]


def stage_turns(name):
    """The same from the stage's own files, a number a material of the packet."""
    resources, materials = stage_files(name)
    return [shown(resources, mobj, script) if script else 1 for mobj, script in materials]


def whispy(resources):
    """Dream Land's eyes and mouth: grpupupu.c attaches their scripts itself.
    What their sprite tables hold is what the scripts show."""
    source = (ROOT / 'src/import/battleship_grpupupu_ground.c').read_text(encoding='utf-8')
    joints = {name: int(at, 16) for name, at in re.findall(
        r'#define llGRPupupuMap(Whispy\w+MatAnimJoint) NDS_RELOC_LVALUE\((0x[0-9a-f]+)u\)', source)}
    assert len(joints) == 10
    actors = resources[152]
    counts = {}
    for name, at in joints.items():
        lists = [ref for joint in range(8) if (ref := actors.pointer_at(at + 4 * joint)) is not None]
        script = actors.pointer_at(lists[0].offset)
        top = 0
        player = motion.Player(resources, (script.asset_id, script.offset),
                               dict(picture=0, next=0, palette=0.0, lfrac=0.0, trau=0.0, trav=0.0,
                                    scau=1.0, scav=1.0, scrollu=0.0, scrollv=0.0))
        for _ in range(400):
            player.tick()
            top = max(top, player.values['picture'])
        part = 'Eyes' if 'Eyes' in name else 'Mouth'
        counts[part] = max(counts.get(part, 0), top + 1)
    return [counts['Eyes'], counts['Mouth']]


def test_the_table_has_what_the_scripts_show():
    ours = table()
    assert sorted(ours) == sorted(KIND.values())
    for name in gx.STAGES:
        if name in ('dreamland',):
            continue
        source = stage_turns(name)
        row = ours.get(KIND.get(name), [])
        # Zebes' last is the acid, which mixes two pictures: it stands.
        if name == 'zebes':
            assert source.pop() == 1
        assert row + [1] * (len(source) - len(row)) == source, name


def test_dream_lands_are_whispys():
    resources, materials = stage_files('dreamland')
    assert table()['Pupupu'] == whispy(resources)
    # The packet has them first, the eyes' list before the mouth's.
    assert [mobj for mobj, _ in materials[:2]] == [(152, 0xF18), (152, 0x13D8)]


CODE = r'''
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef int32_t s32;
#define TRUE 1
#define FALSE 0
#include <nds/nds_stage_gx.h>
static struct { NDSStageGxTurn *turns; u32 turn_count; } sNdsStageLive;
@CODE@
/* n palettes, then texels as the converter packs them and its own palette. */
static int number(void)
{
    u32 n, bytes, entries, i, k; u16 colors[17][16], own[16], out[16]; static u8 packed[4096];
    if (scanf("%u %u %u", &n, &bytes, &entries) != 3) return 1;
    for (k = 0; k < n; k++) for (i = 0; i < 16; i++) if (scanf("%hx", &colors[k][i]) != 1) return 1;
    for (i = 0; i < 16; i++) if (scanf("%hx", &own[i]) != 1) return 1;
    for (i = 0; i < bytes; i++) if (scanf("%hhx", &packed[i]) != 1) return 1;
    ndsRendererHardwareRenumberTexels(packed, bytes, colors[0], own, entries);
    for (i = 0; i < bytes; i++) printf("%x ", packed[i]);
    for (i = 0; i < 16; i++) printf("%x ", own[i]);
    for (k = 0; k < n; k++) {
        printf("%d ", (int)ndsRendererHardwareIndexPalette(colors[0], colors[k], out));
        for (i = 0; i < 16; i++) printf("%x ", out[i]);
    }
    return 0;
}
/* A tick a line: what the material shows -> the words of its run. */
static int turn(void)
{
    u32 kind, count, words[2] = { 0, 0 }, i; float value; float palette; u16 picture[2];
    NDSStageGxTurnWords shown[16]; NDSStageGxTurn row = { words, shown, 0, 0xffff };
    if (scanf("%u %u", &kind, &count) != 2) return 1;
    for (i = 0; i < 16; i++) { shown[i].texture = 100 + i; shown[i].palette = 200 + i; }
    row.kind = (u8)kind; row.count = (u8)count;
    row.watch = (kind == NDS_STAGE_GX_TURN_PALETTE) ? (const u16 *)(const void *)&palette + 1 : picture;
    sNdsStageLive.turns = &row; sNdsStageLive.turn_count = 1;
    while (scanf("%f", &value) == 1) {
        palette = value; picture[0] = (u16)value; picture[1] = 7;
        ndsStageLiveTurn();
        printf("%u %u\n", words[0], words[1]);
    }
    return 0;
}
int main(int argc, char **argv) { (void)argc; return (argv[1][0] == 'n') ? number() : turn(); }
'''


@pytest.fixture(scope='module')
def ours(tmp_path_factory):
    convert = (ROOT / 'src/nds/nds_renderer_texture_convert.c').read_text(encoding='utf-8')
    live = (ROOT / 'src/port/renderer_adapter_stage_live.c').read_text(encoding='utf-8')
    code = '\n'.join(function(convert, 'ndsRendererHardware' + name)
                     for name in ('IndexNumber', 'IndexPalette', 'RenumberTexels'))
    code += re.sub(r'__attribute__\(\((?:[^()]|\([^()]*\))*\)\)', '', function(live, 'ndsStageLiveTurn'))
    folder = tmp_path_factory.mktemp('turns')
    (folder / 'turns.c').write_text(CODE.replace('@CODE@', code))
    built = subprocess.run([shutil.which('gcc'), '-std=gnu11', '-O1', '-Wall', '-Werror', '-Wno-attributes',
                            '-fno-strict-aliasing', '-I', str(ROOT / 'include'), str(folder / 'turns.c'),
                            '-o', str(folder / 'turns.exe')], capture_output=True, text=True)
    assert built.returncode == 0, built.stderr

    def run(mode, text):
        ran = subprocess.run([str(folder / 'turns.exe'), mode], input=text, capture_output=True, text=True)
        assert ran.returncode == 0
        return ran.stdout.split()
    return run


def fits(run, palettes, texels):
    """The converter numbers colours as it meets them, clear is 0; the texels
    turned back must show each palette's own colour."""
    base = palettes[0]
    clear = [c < 0x8000 for c in base]
    met = [None] if any(clear[t] for t in texels) else []
    packed = []
    for t in texels:
        if not clear[t] and t not in met:
            met.append(t)
        packed.append(0 if clear[t] else met.index(t))
    own = [0 if t is None else 0x8000 | t for t in met] + [0] * (16 - len(met))
    pairs = [a | b << 4 for a, b in zip(packed[::2], packed[1::2])]
    text = f'{len(palettes)} {len(pairs)} {len(met)}\n'
    text += ' '.join(f'{c:x}' for p in palettes for c in p) + '\n' + ' '.join(f'{c:x}' for c in own + pairs)
    out = [int(word, 16) for word in run('n', text)]
    numbers = [n for byte in out[:len(pairs)] for n in (byte & 15, byte >> 4)]
    first, rest = out[len(pairs):len(pairs) + 16], out[len(pairs) + 16:]
    assert len(rest) == 17 * len(palettes) and rest[1:17] == first
    for k, palette in enumerate(palettes):
        assert rest[17 * k] == 1
        colours = rest[17 * k + 1:17 * k + 17]
        for t, n in zip(texels, numbers):
            assert (n == 0) if clear[t] else (colours[n] == palette[t]), (k, t)
            assert clear[t] or n != 0 or not any(clear)


def source_palettes(resources, mobj, count):
    """As the DS has a colour: 5551 to 1555, blue and red changed about."""
    table_at = motion.MObjSub.read(resources[mobj[0]], mobj[1]).palettes
    out = []
    for n in range(count):
        ref = resources[table_at.asset_id].pointer_at(table_at.offset + 4 * n)
        words = struct.unpack_from('>16H', resources[ref.asset_id].payload, ref.offset)
        out.append([(c >> 11 & 31) | (c >> 6 & 31) << 5 | (c >> 1 & 31) << 10 | (c & 1) << 15 for c in words])
    return out


def test_every_palette_of_a_material_fits_its_texels(ours):
    every_pair = [n for a in range(16) for b in range(16) for n in (a, b)]
    held = 0
    for name, opaque in (('zebes', False), ('metal', True)):
        resources, materials = stage_files(name)
        for (mobj, _), count in zip(materials, table()[KIND[name]]):
            if count < 2:
                continue
            palettes = source_palettes(resources, mobj, count)
            if opaque:      # Meta Crystal's runs write their texels whole
                palettes = [[c | 0x8000 for c in p] for p in palettes]
            fits(ours, palettes, every_pair)
            held += count
    assert held == 55 + 32
    dice = random.Random(64)
    for _ in range(200):
        clear = dice.sample(range(16), dice.randrange(4))
        palettes = [[0 if v in clear else 0x8000 | dice.randrange(0x8000) for v in range(16)] for _ in range(4)]
        fits(ours, palettes, [dice.randrange(16) for _ in range(256)])


def test_a_frame_shows_what_the_script_is_at(ours):
    for name, kind, key in (('zebes', 1, 'palette'), ('metal', 1, 'palette'), ('inishie', 0, 'picture'),
                            ('yamabuki', 0, 'picture'), ('yoster', 0, 'picture')):
        resources, materials = stage_files(name)
        for (mobj, script), count in zip(materials, table()[KIND[name]]):
            if count < 2:
                continue
            player = motion.Player(resources, script, dict(motion.MObjSub.read(resources[mobj[0]], mobj[1]).start))
            values = []
            for _ in range(900):
                player.tick()
                values.append(player.values[key])
            words = [int(w) for w in ours('t', f'{kind} {count}\n' + '\n'.join(map(repr, map(float, values))))]
            assert words == [w for v in values for w in (100 + int(v), 200 + int(v))], (name, mobj)


NEXT = r'''
#include <stdint.h>
#include <stdio.h>
typedef uint8_t u8; typedef uint32_t u32;
static struct { u32 scene, row_count; struct { u8 count; } rows[24]; } sNdsNativeStageTurns;
static volatile u32 gNdsRendererSceneTextureVramResetCount;
@CODE@
int main(void)
{
    u32 shown, rows, battle;
    /* Saffron City's battle leaves its two whirls, three pictures each. */
    sNdsNativeStageTurns.scene = gNdsRendererSceneTextureVramResetCount = 7;
    sNdsNativeStageTurns.row_count = 2;
    sNdsNativeStageTurns.rows[0].count = sNdsNativeStageTurns.rows[1].count = 3;
    for (battle = 0; battle < 2; battle++, gNdsRendererSceneTextureVramResetCount++) {
        rows = ndsStageGxTurnCount(&shown);
        printf("%u %u ", rows, shown);
    }
    return 0;
}
'''


def test_a_stage_without_any_does_not_find_the_last_ones(tmp_path):
    """The full test of 2026-12-25: every 1P Game crashed on the stage behind Saffron City."""
    owners = (ROOT / 'src/nds/nds_renderer_native_owners.c').read_text(encoding='utf-8')
    program = (ROOT / 'src/nds/nds_stage_gx.exec.inc').read_text(encoding='utf-8')
    count, rows = function(program, 'ndsStageGxTurnCount'), function(program, 'ndsStageGxTurns')
    (tmp_path / 'next.c').write_text(NEXT.replace('@CODE@', function(owners, 'ndsRendererNativeStageTurnRowCount') + count))
    built = subprocess.run([shutil.which('gcc'), '-std=gnu11', '-Wall', '-Werror', str(tmp_path / 'next.c'),
                            '-o', str(tmp_path / 'next.exe')], capture_output=True, text=True)
    assert built.returncode == 0, built.stderr
    ran = subprocess.run([str(tmp_path / 'next.exe')], capture_output=True, text=True)
    assert ran.stdout.split() == ['2', '6', '0', '0']
    assert 'ndsRendererNativeStageTurnRowCount()' in rows and '.row_count' not in rows + count
