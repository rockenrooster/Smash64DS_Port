"""stage_material_motion.py against the source's own gcParseMObjMatAnimJoint and
gcPlayMObjMatAnim (sys/objanim.c), compiled for the PC, on every material script
of every native stage."""
from pathlib import Path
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

TICKS = 1700    # two of the longest loop
CODE = r'''
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint32_t u32; typedef int32_t s32; typedef uint16_t u16; typedef uint8_t u8; typedef float f32;
typedef union { u32 pack; struct { u8 r, g, b, a; } s; } SYColorPack;
typedef union { f32 f; s32 s; u32 u; struct { u32 payload : 15, flags : 10, opcode : 7; } command; } AObjEvent32;
typedef struct AObj { struct AObj *next; u8 track, kind; f32 length_invert, length, value_base, value_target, rate_base, rate_target; } AObj;
typedef struct { f32 trau, trav, scau, scav, scrollu, scrollv; SYColorPack primcolor, envcolor, blendcolor, light1color, light2color; u32 unk4C, unk68, unk6C, unk70, unk74; } MObjSub;
typedef struct { MObjSub sub; u16 texture_id_curr, texture_id_next; f32 lfrac, palette_id; AObj *aobj; struct { AObjEvent32 *event32; } matanim_joint; f32 anim_wait, anim_speed, anim_frame; } MObj;
#define ARRAY_COUNT(a) ((s32)(sizeof(a) / sizeof((a)[0])))
#define SQUARE(x) ((x) * (x))
#define AObjAnimAdvance(script) ((script)++)
#define AOBJ_ANIM_NULL (-3.4028235e38F)
#define AOBJ_ANIM_CHANGED (AOBJ_ANIM_NULL / 2.0F)
#define AOBJ_ANIM_END (AOBJ_ANIM_NULL / 3.0F)
enum { nGCAnimKindNone, nGCAnimKindStep, nGCAnimKindLinear, nGCAnimKindCubic, nGCAnimKindSpecial };
@ENUMS@
static AObjEvent32 *script_words; static u32 script_base;
static AObj *gcAddAObjForMObj(MObj *mobj, u8 track)
{ AObj *a = calloc(1, sizeof(*a)); a->track = track; a->next = mobj->aobj; mobj->aobj = a; return a; }
@CODE@
int main(int argc, char **argv)
{
    MObj m; FILE *file = fopen(argv[1], "rb"); u32 head[2], i; f32 start[7];
    (void)argc;
    if (!file || fread(head, 4, 2, file) != 2 || fread(start, 4, 7, file) != 7) return 1;
    script_words = malloc(head[0] * 4);
    if (fread(script_words, 4, head[0], file) != head[0]) return 1;
    memset(&m, 0, sizeof(m));
    m.sub.trau = start[0]; m.sub.trav = start[1]; m.sub.scau = start[2]; m.sub.scav = start[3];
    m.sub.scrollu = start[4]; m.sub.scrollv = start[5]; m.lfrac = start[6];
    m.matanim_joint.event32 = script_words + head[1] / 4; m.anim_speed = 1.0F;
    m.anim_wait = AOBJ_ANIM_CHANGED;    /* gcAddMObjMatAnimJoint */
    for (i = 0; i < @TICKS@; i++) {
        gcParseMObjMatAnimJoint(&m); gcPlayMObjMatAnim(&m);
        printf("%u %u %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g\n", m.texture_id_curr, m.texture_id_next, m.palette_id, m.lfrac,
               m.sub.trau, m.sub.trav, m.sub.scau, m.sub.scav, m.sub.scrollu, m.sub.scrollv);
    }
    return 0;
}
'''
VALUES = ('picture', 'next', 'palette', 'lfrac', 'trau', 'trav', 'scau', 'scav', 'scrollu', 'scrollv')


@pytest.fixture(scope='module')
def player(tmp_path_factory):
    """The source's two functions; a script's pointers are offsets in its file."""
    source = (ROOT / 'decomp/BattleShip-main/decomp/src/sys/objanim.c').read_text(encoding='utf-8')
    header = (ROOT / 'decomp/BattleShip-main/decomp/src/sys/objdef.h').read_text(encoding='utf-8')
    code = '\n'.join(function(source, name) for name in ('gcParseMObjMatAnimJoint', 'gcPlayMObjMatAnim'))
    code = code.replace('mobj->matanim_joint.event32->p;', 'script_words + mobj->matanim_joint.event32->u / 4;')
    enums = ''
    for first in ('nGCAnimEvent32End,', 'nGCAnimTrackMaterialStart = 13,'):
        at = header.index(first)
        begin = header.rindex('enum', 0, at)
        enums += header[begin:header.index('}', at) + 1] + ';\n'
    folder = tmp_path_factory.mktemp('player')
    (folder / 'player.c').write_text(CODE.replace('@ENUMS@', enums).replace('@CODE@', code)
                                     .replace('@TICKS@', str(TICKS)))
    built = subprocess.run([shutil.which('gcc'), '-std=gnu11', '-O1', '-ffloat-store', '-w', '-fno-strict-aliasing',
                            str(folder / 'player.c'), '-o', str(folder / 'player.exe')],
                           capture_output=True, text=True)
    assert built.returncode == 0, built.stderr
    return folder


def scripts():
    for name in gx.STAGES:
        specs = {k: gx.stage.InputSpec(**v) if isinstance(v, dict) else v
                 for k, v in gx.stage._resolve_stage(name).o2r_inputs.items()}
        resources = {s.file_id: gx.stage.load_o2r(gx.stage._paths.REPO_ROOT, s) for s in specs.values()}
        for mobj, script in gx.material_scripts(resources, specs['stage_map'].file_id).items():
            yield name, resources, mobj, script


def test_every_stage_script_plays_as_in_the_source(player):
    played = {}
    for name, resources, mobj, script in scripts():
        resource = resources[script[0]]
        words = list(struct.unpack(f'>{len(resource.payload) // 4}I', resource.payload[:len(resource.payload) & ~3]))
        for at in range(0, 4 * len(words), 4):
            if (ref := resource.pointer_at(at)) is not None:
                words[at // 4] = ref.offset
        start = motion.MObjSub.read(resources[mobj[0]], mobj[1]).start
        (player / 'script').write_bytes(
            struct.pack('<2I7f', len(words), script[1], *(start[k] for k in (
                'trau', 'trav', 'scau', 'scav', 'scrollu', 'scrollv', 'lfrac'))) +
            struct.pack(f'<{len(words)}I', *words))
        ran = subprocess.run([str(player / 'player.exe'), str(player / 'script')], capture_output=True, text=True)
        assert ran.returncode == 0
        ours = motion.Player(resources, script, dict(start))
        for tick, line in enumerate(ran.stdout.splitlines()):
            ours.tick()
            for key, text in zip(VALUES, line.split()):
                assert abs(ours.values[key] - float(text)) <= 2e-4 * max(1.0, abs(float(text))), (name, mobj, tick, key)
        played[name] = played.get(name, 0) + 1
    # Which stages have any: the others stand still on the N64, too.
    assert played == {'zebes': 18, 'yoster': 2, 'dreamland': 2, 'yamabuki': 2, 'inishie': 4, 'metal': 13}
