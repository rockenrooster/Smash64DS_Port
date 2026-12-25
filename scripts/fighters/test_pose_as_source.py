"""A fighter's clip in the console's pose engine and in the source's parser and player, tick by tick.

nds_ft_pose.c and nds_ft_pose_arm.s run here in an emulated ARM beside ftanim.c's ftAnimParseDObjFigatree, objanim.c's
gcPlayDObjAnimJoint and lbcommon.c's lbCommonPlayTranslateScaledDObjAnim, on made-up clips and what a battle does with
them: a status change at any tick, sometimes two in one, from frame 0, from the running frame or from any other; hitlag,
in which nothing is played; a change of speed within a clip; loops; streams that end at different ticks; scaled
translations; a look at the body in the middle of a tick; poses held between two pictures. test_pose_clock_differential.py
follows only the clock, from frame 0, at one speed and without loops.

The clock (the GObj's anim_frame, which the game's rules read), which joints still move and their flags must be the
source's to the bit. The joints' values are fixed point here and may differ by a little."""
import random
import struct
import sys
import pathlib

import pytest

pytest.importorskip('unicorn')

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / 'scripts/stages'), str(ROOT / 'scripts/menus'), str(ROOT / 'scripts/fighters')]
import test_near_lines as near
import test_pose_start_image as pose
from source_test_helpers import function

pytestmark = near.pytestmark
JOINTS, CLIPS = pose.SLOTS, near.CASES
OPS, REST = CLIPS + 0x60000, CLIPS + 0x90000
NEW, BIND, UPDATE, TICK, END, LOOK, SPEED = range(7)
RUNNING = 0xffffffff
SOURCE = (('ft/ftanim.c', 'ftAnimGetTargetValue'), ('ft/ftanim.c', 'ftAnimParseDObjFigatree'), ('sys/objanim.c', 'gcAddDObjAnimJoint'),
          ('sys/objanim.c', 'gcPlayDObjAnimJoint'), ('sys/objanim.c', 'gcGetInterpValueCubic'), ('sys/objanim.c', 'gcGetAObjValue'),
          ('lb/lbcommon.c', 'lbCommonPlayTranslateScaledDObjAnim'))
SOURCE_HEAD = '''
#include <ft/fighter.h>
#include <sys/objman.h>
#include <sys/obj.h>
#include <sys/interp.h>
AObj *source_gcAddAObjForDObj(DObj *dobj, u8 track);
#define gcAddAObjForDObj source_gcAddAObjForDObj
'''
DRIVER = r'''
typedef struct { GObj gobj; DObj dobj[JOINTS + 1]; FTParts parts[JOINTS + 1]; } Body;
static Body P, O; /* the engine's, the source's */
static FTStruct pf, of; static AObj sAObj[JOINTS + 1][10]; static u8 sAObjN[JOINTS + 1]; static Vec3f sScales[48];
FTStruct *ftGetStruct(GObj *g) { return (g == &O.gobj) ? &of : &pf; }
AObj *source_gcAddAObjForDObj(DObj *dobj, u8 track)
{
    const u32 i = dobj - O.dobj; AObj *a = &sAObj[i][sAObjN[i]++];
    memset(a, 0, sizeof(*a)); a->track = track; a->next = dobj->aobj; dobj->aobj = a; return a;
}
void source_ftAnimParseDObjFigatree(DObj *d); void source_gcAddDObjAnimJoint(DObj *d, AObjEvent32 *s, f32 f);
void source_gcPlayDObjAnimJoint(DObj *d); void source_lbCommonPlayTranslateScaledDObjAnim(DObj *d, Vec3f *s);
/* `what`: 1 the clock, 2 which joints move, 3 their flags, 4 no place for the clip; then the op, the joint, both words. */
struct { u32 what, op, joint, ours, theirs, looks; f32 rotate, translate, scale; } gR;
static f32 far(f32 a, f32 b) { return (a > b) ? a - b : b - a; }
static u32 word(f32 x) { u32 w; memcpy(&w, &x, 4); return w; }
static void wrong(u32 what, u32 op, u32 joint, u32 ours, u32 theirs)
{
    if (gR.what == 0) { gR.what = what; gR.op = op; gR.joint = joint; gR.ours = ours; gR.theirs = theirs; }
}
static void body(Body *b, FTStruct *fp)
{
    u32 i;
    memset(b, 0, sizeof(*b)); fp->attr = &sAttr; fp->fighter_gobj = &b->gobj; b->gobj.obj = &b->dobj[0]; b->gobj.user_data.p = fp;
    for (i = 0; i <= JOINTS; i++) {
        DObj *d = &b->dobj[i];
        d->parent_gobj = &b->gobj; d->anim_speed = 1.0F; d->anim_wait = AOBJ_ANIM_NULL; d->user_data.p = &b->parts[i];
        b->parts[i].joint_id = i ? i + 1 : 0; /* TopN, two more of the root's, then the body's */
        d->parent = i ? d - 1 : DOBJ_PARENT_NULL; d->child = (i < JOINTS) ? d + 1 : NULL;
    }
}
/* ftmain.c:4640: a status change puts every joint back to the model's rest. */
static void rest(Body *b, const f32 (*at)[9])
{
    u32 i;
    for (i = 1; i <= JOINTS; i++) {
        DObj *d = &b->dobj[i];
        memcpy(&d->translate.vec.f, at[i], 12); memcpy(&d->rotate.vec.f, at[i] + 3, 12); memcpy(&d->scale.vec.f, at[i] + 6, 12);
        d->flags = DOBJ_FLAG_NONE;
    }
}
static void look(u32 op, u32 joints)
{
    u32 i, k; const u32 a = word(P.gobj.anim_frame), b = word(O.gobj.anim_frame);
    gR.looks++;
    if ((a != b) && (((a | b) << 1) != 0)) wrong(1, op, 0, a, b); /* 0 and -0 are one frame */
    for (i = 1; i <= joints; i++) {
        const DObj *p = &P.dobj[i], *o = &O.dobj[i];
        if ((p->anim_wait == AOBJ_ANIM_NULL) != (o->anim_wait == AOBJ_ANIM_NULL)) wrong(2, op, i, word(p->anim_wait), word(o->anim_wait));
        if (p->flags != o->flags) wrong(3, op, i, p->flags, o->flags);
        for (k = 0; k < 3; k++) {
            const f32 r = far((&p->rotate.vec.f.x)[k], (&o->rotate.vec.f.x)[k]), t = far((&p->translate.vec.f.x)[k], (&o->translate.vec.f.x)[k]),
                s = far((&p->scale.vec.f.x)[k], (&o->scale.vec.f.x)[k]);
            if (!(r <= gR.rotate)) gR.rotate = r;
            if (!(t <= gR.translate)) gR.translate = t;
            if (!(s <= gR.scale)) gR.scale = s;
        }
    }
}
/* NEW scaled | BIND clip size begin speed | UPDATE drawn | TICK owe | END | LOOK | SPEED speed */
void drive(const u32 *op, u32 n, const f32 (*at_rest)[9], const Vec3f *scales)
{
    extern u32 gNdsFtPoseMayOwe; extern volatile u32 gNdsFtPoseEvalTick; void ndsFtPoseSettleAll(void);
    u32 i, at = 0, lo, hi, all = 1; Vec3f *scaled = NULL;

    memset(&gR, 0, sizeof(gR)); memcpy(sScales, scales, sizeof(sScales));
    sAttr.commonparts_container = &sParts; sParts.commonparts[0].dobjdesc = sDesc;
    for (i = 0; i < 48; i++) sDesc[i].id = (i >= 44) ? DOBJ_ARRAY_MAX : 0;
    while (at < n) {
        const u32 here = at;
        switch (op[at++]) {
        case 0:
            ndsFtPoseRelease(&P.gobj); body(&P, &pf); body(&O, &of); memset(sAObjN, 0, sizeof(sAObjN));
            scaled = op[at++] ? sScales : NULL; pf.anim_desc.word = 0x40; rest(&P, at_rest); rest(&O, at_rest);
            break;
        case 1: {
            const u8 *clip = (const u8 *)op[at]; const u32 *table = (const u32 *)clip;
            const f32 begin = (op[at + 2] == ~0u) ? ((O.gobj.anim_frame > 0.0F) ? O.gobj.anim_frame : 0.0F) : *(const f32 *)&op[at + 2];
            rest(&P, at_rest); rest(&O, at_rest); ndsFtPoseForgo(&P.gobj); P.gobj.anim_frame = O.gobj.anim_frame = begin;
            if (!ndsFtPoseBindTree(&P.dobj[1], (void **)clip, clip, op[at + 1], NULL, begin)) { wrong(4, here, 0, 0, 0); return; }
            for (i = 1; i <= JOINTS; i++) {
                if (table[i - 1]) source_gcAddDObjAnimJoint(&O.dobj[i], (AObjEvent32 *)(clip + table[i - 1]), begin);
                else O.dobj[i].anim_wait = AOBJ_ANIM_NULL;
            }
            for (i = 0; i <= JOINTS; i++) P.dobj[i].anim_speed = O.dobj[i].anim_speed = *(const f32 *)&op[at + 3];
            at += 4; all = 2; break; }
        case 2:
            gNdsFtPoseEvalTick = op[at++]; all = gNdsFtPoseEvalTick || (all == 2); /* a clip's first tick is always evaluated */
            ndsFtPoseUpdate(&P.gobj, &pf, scaled, &lo, &hi);
            for (i = 0; i <= JOINTS; i++) {
                source_ftAnimParseDObjFigatree(&O.dobj[i]);
                if (scaled) source_lbCommonPlayTranslateScaledDObjAnim(&O.dobj[i], &sScales[O.parts[i].joint_id]);
                else source_gcPlayDObjAnimJoint(&O.dobj[i]);
            }
            break;
        case 3: gNdsFtPoseMayOwe = op[at++]; break;
        case 4: gNdsFtPoseMayOwe = 0; ndsFtPoseSettleAll(); look(here, all ? JOINTS : 2); break;
        case 5: ndsFtPoseLook(&P.gobj); look(here, all ? JOINTS : 2); break;
        case 6: for (i = 0; i <= JOINTS; i++) P.dobj[i].anim_speed = O.dobj[i].anim_speed = *(const f32 *)&op[at]; at++; break;
        }
    }
}
'''


@pytest.fixture(autouse=True, scope='module')
def quiet_faults():
    import faulthandler
    on = faulthandler.is_enabled()
    faulthandler.disable()
    yield
    if on:
        faulthandler.enable()


def driver():
    """test_pose_start_image.py's surroundings of the engine, with two bodies in place of its one."""
    head, rest = pose.DRIVER.split('static FTStruct sFighter;')
    rest = 'static FTAttributes sAttr;' + rest.split('static FTAttributes sAttr;')[1]
    rest = rest.split('/* The clip from `begin` on')[0].replace('FTStruct *ftGetStruct(GObj *g) { (void)g; return &sFighter; }\n', '')
    kept = '\n'.join(l for l in rest.split('\n') if 'sBody' not in l)
    return head + kept + DRIVER.replace('JOINTS', str(JOINTS))


@pytest.fixture(scope='module')
def console(tmp_path_factory):
    folder = tmp_path_factory.mktemp('pose')
    (folder / 'nds').mkdir()
    texts = {file: (near.DECOMP / file).read_text(encoding='utf-8') for file, _ in SOURCE}
    source = SOURCE_HEAD + ''.join(f'#define {name} source_{name}\n' for _, name in SOURCE) + '\n'.join(
        function(texts[file], name) for file, name in SOURCE)
    for name, text in {'nds_build_config.h': pose.CONFIG, 'nds/nds_p4.h': pose.P4, 'nds/nds_arm9_wram.h': pose.WRAM, 'driver.c': driver(),
                       'source.c': source, 'layout.ld': pose.LAYOUT.replace('ENTRY(play)', 'ENTRY(drive)')}.items():
        (folder / name).write_text(text, encoding='utf-8')
    units = {'driver.o': folder / 'driver.c', 'source.o': folder / 'source.c', 'pose.o': ROOT / 'src/nds/nds_ft_pose.c'}
    for out, unit in units.items():
        near.run(near.GCC + 'gcc', '-std=gnu11', '-O2', '-ffunction-sections', '-fdata-sections', '-march=armv5te', '-mtune=arm946e-s', '-mthumb',
                 '-w', '-D_LANGUAGE_C', '-DSSB64_TARGET_NDS', '-DREGION_US', '-DAVOID_UB', '-DARM9', f'-I{folder}', f'-I{ROOT}/include',
                 f'-I{near.DECOMP}', f'-I{near.DECOMP}/sys', '-IC:/devkitPro/calico/include', '-IC:/devkitPro/libnds/include', '-include',
                 folder / 'nds_build_config.h', '-c', unit, '-o', folder / out)
    near.run(near.GCC + 'gcc', '-march=armv5te', '-mthumb', '-c', ROOT / 'src/nds/nds_ft_pose_arm.s', '-o', folder / 'arm.o')
    elf = folder / 'pose.elf'
    near.run(near.GCC + 'gcc', '-march=armv5te', '-mthumb', '-nostartfiles', '-T', folder / 'layout.ld', '-Wl,--gc-sections', '-Wl,-u,drive',
             '-Wl,--no-warn-rwx-segments', *(folder / o for o in units), folder / 'arm.o', '-o', elf, '-lgcc', '-lc', '-lgcc')
    names = {l.split()[2]: int(l.split()[0], 16) for l in near.run(near.GCC + 'nm', elf).splitlines() if len(l.split()) == 3}
    machine = near.Console(elf.read_bytes(), names)
    r = random.Random(64)
    machine.clips, at, packed = [], CLIPS, b''
    while len(machine.clips) < 60:
        clip = pose.clip_of([b'' if r.random() < 0.15 else stream(r) for _ in range(JOINTS)])
        machine.clips.append((at + len(packed), len(clip)))
        packed += clip
    assert at + len(packed) <= OPS
    machine.mu.mem_write(at, packed)
    return machine


def stream(r):
    """One joint's commands as the game's clips have them: every track is set at frame 0, and each of its segments lasts
    until its next key, some beside several of the others'; an end or a loop. No track ends with a step (9, 10): at an odd
    speed the last bit of a sum decides whether it is still taken with the stream's end, here as in the source, and no
    clip of the game shows it (10,000 starts at random frames and speeds)."""
    tracks = [i for i in range(10) if i != 3 and r.random() < 0.4] or [r.randrange(3)]
    # A quarter turn, 60 units and a third in scale at the most; rates to match (ftanim.c:15, a track's units).
    most = lambda i, rate: (800, 60 if not rate else 200, 1300 if not rate else 800)[0 if i < 3 else 1 if i < 7 else 2]
    out, turns, left = [], [], dict.fromkeys(tracks, 0)

    def key(op, ids, frames=None):
        out.append(op | sum(32 << i for i in ids) | (0x8000 if frames is not None else 0))
        if frames is not None:
            out.append(frames)
        for i in ids:
            for rate in {1: (), 14: (), 6: (1,), 4: (0, 1), 5: (0, 1)}.get(op, (0,)):
                out.append((4096 if i > 6 and not rate else 0) + r.randint(-most(i, rate), most(i, rate)) & 0xffff)
    key(r.choice((8, 10)), tracks)
    steps = r.randint(1, 9)
    while steps > 0 or any(left.values()):
        steps -= 1
        free, busy = [i for i in tracks if not left[i]], [n for n in left.values() if n]
        if not busy:
            turns.append(len(out))
        wait = min(busy) if busy else r.randint(1, 14)
        longer = [i for i in free if steps > 0 and r.random() < 0.25]
        if longer:
            more = r.randint(1, 12)
            key(r.choice((3, 5, 8)), longer, wait + more)
            left.update(dict.fromkeys(longer, wait + more))
        if r.random() < 0.1:
            key(14, r.choice(([], [0], [1])))
        exact = [i for i in free if i not in longer]
        if exact and r.random() < 0.3:
            key(r.choice((3, 5, 8, 10) if steps > 0 else (3, 5, 8)), exact[:1], wait)
            exact = exact[1:]
        key(r.choice((2, 4, 7, 9) if steps > 0 else (2, 4, 7)) if exact else 1, exact, wait)
        if r.random() < 0.1:
            key(6, tracks[:1])
        left = {i: max(n - wait, 0) for i, n in left.items()}
    if r.random() < 0.3:
        out.append(13)
        out.append((r.choice(turns) - len(out)) * 2 & 0xffff)
    out.append(0)
    return struct.pack(f'<{len(out)}H', *out)


SPEEDS = [1.0] * 10 + [0.5, 0.75, 2.0, 0.0, 1.35] + [16 / (damage * 1.62 + 4) for damage in (1, 3, 7, 12, 20, 35)]


def battle(r, clips, hold):
    """`hold` ticks a picture: the body stands still on the others, and no clip changes its speed under them."""
    bits = lambda x: struct.unpack('<I', struct.pack('<f', x))[0]
    ops = [NEW, r.random() < 0.3]

    def bind():
        begin = r.choice((0, 0, 0, RUNNING, bits(float(r.randrange(1, 30))), bits(r.uniform(0, 30))))
        ops.extend((BIND, *r.choice(clips), begin, bits(r.choice(SPEEDS))))
    owes = r.random() < 0.8
    ops += [TICK, owes]
    bind()
    ops += [UPDATE, 1, END]
    for tick in range(60):
        drawn = tick % hold == hold - 1
        ops += [TICK, owes]
        if r.random() > 0.06:                       # else hitlag
            if hold == 1 and r.random() < 0.04:
                ops += [SPEED, bits(r.choice(SPEEDS))]
            ops += [UPDATE, drawn]
            if r.random() < 0.1:
                ops += [LOOK]
            while r.random() < 0.08:
                bind()
                ops += [UPDATE, drawn]
                if r.random() < 0.3:
                    ops += [LOOK]
        ops += [END]
    return [int(o) for o in ops]


@pytest.mark.parametrize('hold', (1, 2, 3), ids=lambda n: f'{n} ticks a picture')
def test_a_battle_leaves_what_the_source_leaves(console, hold):
    r, looks = random.Random(hold), 0
    for turn in range(40):
        ops = battle(r, console.clips, hold)
        console.mu.mem_write(OPS, struct.pack(f'<{len(ops)}I', *ops))
        at_rest = [v for _ in range(JOINTS + 1) for v in ([r.uniform(-80, 200) for _ in range(3)] + [r.uniform(-3, 3) for _ in range(3)] + [1.0] * 3)]
        console.mu.mem_write(REST, struct.pack(f'<{len(at_rest)}f', *at_rest))
        console.mu.mem_write(REST + 0x4000, struct.pack('<144f', *(r.uniform(0.7, 1.4) for _ in range(144))))
        console.call('drive', OPS, len(ops), REST, REST + 0x4000)
        what, op, joint, ours, theirs, looked, rotate, translate, scale = struct.unpack('<6I3f', console.mu.mem_read(console.names['gR'], 36))
        assert what == 0, (turn, ('', 'clock', 'moving joints', 'flags', 'no place')[what], op, ops[op], joint, hex(ours), hex(theirs))
        assert rotate < 0.02 and translate < 0.5 and scale < 0.01, (turn, rotate, translate, scale)
        looks += looked
    assert looks > 2000
