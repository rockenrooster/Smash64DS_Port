"""The slope contour (src/port/nds_ft_slope.c) against the source's own code.

Until 23 December 2026 mpCommonUpdateFighterSlopeContour had no body: feet hung in the air over a slope or stood in it.
The console's code does it in fixed point and by another way than the source, so both run here in an emulated ARM
(unicorn), the source's functions as they stand in the decompilation, compiled with the same compiler, on the same
fighters: legs of the cast in random poses, scaled and mirrored and on the animation-lock walk too, on floors as steep as
the stages have them. What the game sees of a leg is where its knee and its foot are and how they are turned; the sine
table has 4096 steps a turn, and one step moves the foot of the longest leg by half a unit."""
import math
import pathlib
import random
import re
import struct
import subprocess

import pytest

unicorn = pytest.importorskip('unicorn')
from unicorn import arm_const as reg

ROOT = pathlib.Path(__file__).resolve().parents[2]
GCC = 'C:/devkitPro/devkitARM/bin/arm-none-eabi-'
DECOMP = ROOT / 'decomp/BattleShip-main/decomp/src'
pytestmark = pytest.mark.skipif(not (pathlib.Path(GCC + 'gcc.exe').exists() and DECOMP.exists()),
                                reason='needs devkitARM and the source tree')
IN, OUT, STACK, END = 0x10000000, 0x10010000, 0x0e00f000, 0x0f000000

# Every function the source's slope contour comes to.
SOURCE = {
    'sys/vector.c': ('syVectorNorm3D', 'syVectorScale3D', 'syVectorMag3D', 'syVectorAngleDiff3D', 'syVectorNormCross3D'),
    'sys/utils.c': ('syUtilsTan', 'syUtilsArcTan', 'syUtilsArcTan2', 'syUtilsArcSin', 'syUtilsArcCos'),
    'lb/lbcommon.c': ('lbCommonSin', 'lbCommonCos', 'lbCommonSim3D', 'lbCommonCross3D'),
    'gm/gmcollision.c': ('gmCollisionCopyMatrix', 'gmCollisionTransformMatrixAll', 'gmCollisionSetMatrixNcs',
                         'gmCollisionGetWorldPosition', 'func_ovl2_800ED490', 'gmCollisionSetInvertMatrix',
                         'func_ovl2_800EDBA4', 'func_ovl2_800EDE00', 'gmCollisionGetFighterPartsWorldPosition',
                         'func_ovl2_800EE018'),
    'ft/ftparam.c': ('ftParamsUpdateFighterPartsTransformAll', 'func_ovl2_800EBA6C', 'func_ovl2_800EBB3C',
                     'func_ovl2_800EBC0C', 'func_ovl2_800EBD08'),
    'mp/mpcommon.c': ('func_ovl2_800DDF74', 'mpCommonUpdateFighterSlopeContour'),
}
CONFIG = '''#pragma once
#define NDS_JOINT_RESIDENT 1
#define NDS_DIAG(x) ((void)0)
'''
DRIVER = r'''
#include <string.h>
#include <ft/fighter.h>
#include <sys/objman.h>
#include <nds/nds_ft_slope.h>

enum { ROOT, WAIST, PELVIS, RHIP, RTHIGH, RSHIN, RFOOT, LHIP, LTHIGH, LSHIN, LFOOT, JOINTS };
typedef struct {
    f32 joint[JOINTS][9];               /* translate, rotate, scale */
    f32 shin[2], least, steep;
    s32 lr, contour, locks, vertices;
    f32 floor[16][2];                   /* left to right */
} Case;
static const Case *sCase;
static FTStruct sFighter; static FTAttributes sAttr;
static struct { GObj gobj; DObj dobj[JOINTS]; FTParts parts[JOINTS]; } sBody;
u32 gNdsFtPoseOwed, gNdsFtPoseMayOwe;
volatile u32 gNdsBattleBetweenTicks, gNdsTaskmanHeapGeneration, gNdsFtPartsLatchWrites;
FTParts *sFTManagerPartsAllocBuf;
FTStruct *ftGetStruct(GObj *g) { (void)g; return &sFighter; }
void ndsFtPoseLookSlow(const GObj *g) { (void)g; }
void ftParamsUpdateFighterPartsTransformAll(DObj *d) { (void)d; }
void scManagerRunPrintGObjStatus(void) { }
void syDebugPrintf(const char *s, ...) { (void)s; }
float sinf(float); float cosf(float);
float __sinf(float x) { return sinf(x); }
float __cosf(float x) { return cosf(x); }
/* As nds_ftr_lean_kernel.c's. */
extern u16 gSYSinTable[0x800];
u16 gNdsFtrLeanSinHalf[0x400];
const u16 *ndsFtrLeanSinTable(void) { memcpy(gNdsFtrLeanSinHalf, gSYSinTable, sizeof(gNdsFtrLeanSinHalf)); return gNdsFtrLeanSinHalf; }

sb32 mpCollisionGetFCCommonFloor(s32 line, Vec3f *at, f32 *dist, u32 *flags, Vec3f *angle)
{
    s32 i;
    (void)line; (void)flags; (void)angle;
    for (i = 1; i < sCase->vertices; i++) {
        const f32 *a = sCase->floor[i - 1], *b = sCase->floor[i];
        if ((at->x >= a[0]) && (at->x <= b[0])) {
            *dist = ((a[1] == b[1]) ? a[1] : a[1] + ((at->x - a[0]) / (b[0] - a[0])) * (b[1] - a[1])) - at->y;
            return TRUE;
        }
    }
    return FALSE;
}
void mpCollisionGetFloorEdgeL(s32 line, Vec3f *at) { (void)line; at->x = sCase->floor[0][0]; at->y = sCase->floor[0][1]; }
void mpCollisionGetFloorEdgeR(s32 line, Vec3f *at)
{ (void)line; at->x = sCase->floor[sCase->vertices - 1][0]; at->y = sCase->floor[sCase->vertices - 1][1]; }

void source_gmCollisionTransformMatrixAll(DObj *dobj, FTParts *parts, Mtx44f mtx);
void source_mpCommonUpdateFighterSlopeContour(GObj *g);

/* One fighter, his feet once put on the floor; the joints' angles after it. */
void play(const Case *c, u32 console, f32 *out)
{
    static const u8 parent[JOINTS] = { 0, ROOT, WAIST, PELVIS, RHIP, RTHIGH, RSHIN, PELVIS, LHIP, LTHIGH, LSHIN };
    static const u8 id[JOINTS] = { nFTPartsJointTopN, 4, 5, 23, 24, 25, 26, 18, 19, 20, 21 };
    s32 i;

    extern volatile u32 gNdsHurtboxLatchEpoch;

    sCase = c;
    gNdsHurtboxLatchEpoch++;            /* another fighter in the same joints */
    memset(&sBody, 0, sizeof(sBody)); memset(&sFighter, 0, sizeof(sFighter)); memset(&sAttr, 0, sizeof(sAttr));
    sBody.gobj.obj = &sBody.dobj[ROOT]; sBody.gobj.id = nGCCommonKindFighter;
    sFighter.attr = &sAttr; sFighter.fighter_gobj = &sBody.gobj; sFighter.lr = c->lr; sFighter.ga = nMPKineticsGround;
    sFighter.slope_contour = c->contour; sFighter.is_use_animlocks = c->locks;
    sAttr.joint_rfoot_id = 23; sAttr.joint_lfoot_id = 18;
    sAttr.joint_rfoot_rotate = c->shin[0]; sAttr.joint_lfoot_rotate = c->shin[1];
    sAttr.unk_0x31C = c->least; sAttr.unk_0x320 = c->steep;
    for (i = 0; i < JOINTS; i++) {
        DObj *d = &sBody.dobj[i], *p = &sBody.dobj[parent[i]];
        memcpy(&d->translate.vec.f, &c->joint[i][0], 12); memcpy(&d->rotate.vec.f, &c->joint[i][3], 12);
        memcpy(&d->scale.vec.f, &c->joint[i][6], 12);
        d->parent_gobj = &sBody.gobj; d->user_data.p = &sBody.parts[i]; sBody.parts[i].joint_id = id[i];
        sFighter.joints[id[i]] = d;
        d->parent = i ? p : DOBJ_PARENT_NULL;
        if (i) { DObj **at = &p->child; while (*at != NULL) at = &(*at)->sib_next; *at = d; }
    }
    for (i = RHIP; i <= LHIP; i += LHIP - RHIP) if (!c->locks) {
        /* ftParamSetAnimLocks. */
        source_gmCollisionTransformMatrixAll(&sBody.dobj[i], &sBody.parts[i], sBody.parts[i].unk_dobjtrans_0x10);
        sBody.parts[i].transform_update_mode = 3;
    }
    ndsFtSlopeHips(&sFighter, !c->locks);
    /* The angle of the line at the fighter's place, as mpCollisionGetFCCommon has it. */
    sFighter.coll_data.floor_angle.y = 1.0F;
    for (i = 1; i < c->vertices; i++) if ((c->joint[ROOT][0] >= c->floor[i - 1][0]) && (c->joint[ROOT][0] <= c->floor[i][0])) {
        const f32 x = c->floor[i - 1][1] - c->floor[i][1], y = c->floor[i][0] - c->floor[i - 1][0], n = 1.0F / __builtin_sqrtf(x * x + y * y);
        sFighter.coll_data.floor_angle.x = x * n; sFighter.coll_data.floor_angle.y = y * n;
        break;
    }
    if (console == 0) source_mpCommonUpdateFighterSlopeContour(&sBody.gobj);
    else ndsFtSlopeContour(&sBody.gobj, sFighter.slope_contour);
    for (i = 0; i < JOINTS; i++) { memcpy(out, &sBody.dobj[i].rotate.vec.f, 12); out += 3; }
}
'''
LAYOUT = '''ENTRY(play)
SECTIONS { . = 0x02000000; .text : { *(.text*) *(.itcm*) *(.glue*) *(.rodata*) } .ARM.exidx : { *(.ARM.exidx*) }
.data : { *(.data*) } .bss : { *(.bss*) *(.dtcm*) *(COMMON) } }
'''


@pytest.fixture(autouse=True, scope='module')
def quiet_faults():
    """The emulator commits its memory from a handler of its own faults, and pytest would print each."""
    import faulthandler
    on = faulthandler.is_enabled()
    faulthandler.disable()
    yield
    if on:
        faulthandler.enable()


def run(*command):
    r = subprocess.run([str(c) for c in command], capture_output=True, text=True)
    assert r.returncode == 0, r.stderr[-3000:]
    return r.stdout


def source_unit(source=SOURCE):
    """The source's functions, each named source_..., with the sine table lbCommonSin reads."""
    names = [n for group in source.values() for n in group]
    head = ['#include <ft/fighter.h>', '#include <sys/objman.h>', '#include <macros.h>', '#include <math.h>',
            '#define DObjGetStruct(gobj) ((DObj *)((gobj)->obj))', 'void scManagerRunPrintGObjStatus(void);'] + [f'#define {n} source_{n}' for n in names]
    body = []
    for file, wanted in source.items():
        text = (DECOMP / file).read_text(encoding='utf-8', errors='replace')
        if file == 'lb/lbcommon.c':
            body.append(re.search(r'^f32 dLBCommonSinLookup.*?^\};', text, re.M | re.S).group(0))
        for name in wanted:
            found = re.findall(r'^(?:\w+[ *]+)+%s\((?:[^;{]*?)\)\s*\n\{.*?^\}' % name, text, re.M | re.S)
            assert len(found) == 1, (name, len(found))
            head.append(found[0].split('\n{')[0].replace('\n', ' ') + ';')
            body.append(found[0])
    return '\n'.join(head + body)


def build(folder, change=None):
    """The console's code, or a copy with `change` made to nds_ft_slope.c, linked with the source's and the driver."""
    return linked(folder, 'play', {'driver.c': DRIVER, 'source.c': source_unit(), 'slope.c': changed('src/port/nds_ft_slope.c', change)},
                  (('driver.c', '-mthumb'), ('source.c', '-mthumb'), ('slope.c', '-mthumb'),
                   (ROOT / 'src/port/nds_hurtbox_reject.c', '-marm'),
                   (ROOT / 'src/import/battleship_sys_utils.c', '-mthumb'), (DECOMP / 'sys/sintable.c', '-mthumb'),
                   (ROOT / 'src/nds/nds_hurtbox_arm.s', '-mthumb')))


def changed(file, change=None):
    """A source file's text, with `change` (what, by what) made in it."""
    text = (ROOT / file).read_text(encoding='utf-8')
    if change is not None:
        assert text.count(change[0]) == 1
        text = text.replace(*change)
    return text


def linked(folder, entries, texts, units):
    """`units` (a file, those of `texts` too, and its state) linked around the functions `entries`; -> the image and its symbols."""
    folder.mkdir(parents=True, exist_ok=True)
    for name, text in {**texts, 'nds_build_config.h': CONFIG, 'layout.ld': LAYOUT.replace('play', entries.split()[0])}.items():
        (folder / name).write_text(text, encoding='utf-8')
    flags = ['-std=gnu11', '-O2', '-ffunction-sections', '-fdata-sections', '-march=armv5te', '-mtune=arm946e-s', '-w',
             '-Wno-error=int-conversion', f'-I{folder}', '-D_LANGUAGE_C', '-DSSB64_TARGET_NDS', '-DREGION_US', '-DAVOID_UB', '-DARM9', f'-I{ROOT}/include',
             f'-I{DECOMP}', f'-I{DECOMP}/sys', f'-I{ROOT}/decomp/BattleShip-main/decomp', '-IC:/devkitPro/calico/include',
             '-IC:/devkitPro/libnds/include', '-include', folder / 'nds_build_config.h']
    objects = []
    for unit, state in units:
        path = folder / unit
        objects.append(folder / (path.name + '.o'))
        run(GCC + 'gcc', *(['-march=armv5te'] if path.suffix == '.s' else flags), state, '-c', path, '-o', objects[-1])
    elf = folder / 't.elf'
    run(GCC + 'gcc', '-march=armv5te', '-mthumb', '-nostartfiles', '-T', folder / 'layout.ld', '-Wl,--gc-sections',
        *(f'-Wl,-u,{name}' for name in entries.split()), '-Wl,--no-warn-rwx-segments', *objects, '-o', elf, '-lgcc', '-lc', '-lm', '-lgcc')
    names = {l.split()[2]: int(l.split()[0], 16) for l in run(GCC + 'nm', elf).splitlines() if len(l.split()) == 3}
    return elf.read_bytes(), names


class Console:
    """The emulated ARM with the two math units."""

    def __init__(self, elf, names):
        self.names, self.mu = names, unicorn.Uc(unicorn.UC_ARCH_ARM, unicorn.UC_MODE_ARM)
        mu = self.mu
        mu.ctl_set_cpu_model(reg.UC_CPU_ARM_946)
        for at, size in ((0x02000000, 0x400000), (0x0e000000, 0x10000), (END, 0x1000), (IN, 0x100000)):
            mu.mem_map(at, size)
        self.unit = bytearray(0x1000)
        mu.mmio_map(0x04000000, 0x1000, self.read, None, self.write, None)
        headers, = struct.unpack_from('<I', elf, 28)
        for i in range(struct.unpack_from('<H', elf, 44)[0]):
            kind, offset, at, _, size, _, _, _ = struct.unpack_from('<8I', elf, headers + 32 * i)
            if kind == 1:
                mu.mem_write(at, elf[offset:offset + size])

    def write(self, mu, offset, size, value, _):
        self.unit[offset:offset + size] = (value & ((1 << (8 * size)) - 1)).to_bytes(size, 'little')

    def read(self, mu, offset, size, _):
        u = self.unit
        if 0x2a0 <= offset < 0x2b0:
            wide = u[0x280] & 3
            a, = struct.unpack_from('<i' if wide == 0 else '<q', u, 0x290)
            b, = struct.unpack_from('<q' if wide == 2 else '<i', u, 0x298)
            q = abs(a) // abs(b) * (1 if (a < 0) == (b < 0) else -1)
            struct.pack_into('<QQ', u, 0x2a0, q & (1 << 64) - 1, (a - q * b) & (1 << 64) - 1)
        elif 0x2b4 <= offset < 0x2b8:
            v, = struct.unpack_from('<Q' if u[0x2b0] & 1 else '<I', u, 0x2b8)
            struct.pack_into('<I', u, 0x2b4, math.isqrt(v))
        elif offset in (0x280, 0x2b0):
            return u[offset] & 3                    # never busy
        return int.from_bytes(u[offset:offset + size], 'little')

    def play(self, case, console):
        mu = self.mu
        mu.mem_write(IN, case)
        for r, v in ((reg.UC_ARM_REG_R0, IN), (reg.UC_ARM_REG_R1, console), (reg.UC_ARM_REG_R2, OUT),
                     (reg.UC_ARM_REG_SP, STACK), (reg.UC_ARM_REG_LR, END)):
            mu.reg_write(r, v)
        mu.emu_start(self.names['play'] | 1, END)
        v = struct.unpack('<33f', mu.mem_read(OUT, 132))
        return [v[i:i + 3] for i in range(0, 33, 3)]


ROOT_, WAIST, PELVIS, RHIP, RTHIGH, RSHIN, RFOOT, LHIP, LTHIGH, LSHIN, LFOOT = range(11)
STEP = 2 * math.pi / 4096
# (size, the hip's place, the thigh's length, the shin's, the least height of the hip) of some of the cast.
CAST = {'Mario': (1.12, (-31.68, -20.65, -3.0), 55.58, 60.891, 50.0), 'Fox': (1.0, (-33.29, -32.34, 11.22), 106.63, 89.754, 50.0),
        'Donkey': (1.25, (-67.79, -13.63, -2.63), 132.63, 152.787, 50.0), 'Samus': (1.0, (-33.15, -76.13, -16.54), 160.9, 176.271, 100.0),
        'Kirby': (0.95, (-30.0, -5.0, 0.0), 14.0, 61.848, 50.0)}
GIANT = {'GDonkey': (2.0, *CAST['Donkey'][1:])}         # Donkey Kong's legs at the size of his own file (215_GDonkeyMain.c)


def case(joints, shin, least, floor, lr=1, contour=3, locks=0, steep=0.5235988):
    data = b''.join(struct.pack('<9f', *t, *r, *s) for t, r, s in joints)
    data += struct.pack('<4f4i', *shin, least, steep, lr, contour, locks, len(floor))
    return data + b''.join(struct.pack('<2f', *p) for p in floor) + bytes(8 * (16 - len(floor)))


def local(joint):
    """The joint's matrix as the game takes it: angles cut to the sine table's steps."""
    t, r, s = joint
    a = [int(struct.unpack('<f', struct.pack('<f', v))[0] / STEP) * STEP for v in r]
    (sx, sy, sz), (cx, cy, cz) = [math.sin(v) for v in a], [math.cos(v) for v in a]
    m = [[cy * cz, cy * sz, -sy], [sx * sy * cz - cx * sz, sx * sy * sz + cx * cz, sx * cy],
         [cx * sy * cz + sx * sz, cx * sy * sz - sx * cz, cx * cy]]
    return [[v * s[i] for v in m[i]] for i in range(3)], t


def carry(p, m):
    return [sum(p[k] * m[0][k][c] for k in range(3)) + m[1][c] for c in range(3)]


def leg(joints, turned, thigh, shin_length):
    """The knee, the foot and the hinge's direction in the hip's axes, with the angles `turned`."""
    t, _, s = joints[thigh]
    a = local((t, turned[thigh], s))
    t, _, s = joints[thigh + 1]
    b = local((t, turned[thigh + 1], s))
    knee = carry(b[1], a)
    hinge = a[0][2]
    n = math.sqrt(sum(v * v for v in hinge))
    return knee, carry(carry((shin_length, 0, 0), b), a), [v / n for v in hinge]


def fighter(r, name=None):
    """A standing pose and a floor; the case, its joints and the length of the shin."""
    size, hip, thigh, shin, least = {**CAST, **GIANT}[name or r.choice(list(CAST))]
    turn = lambda *spans: tuple(r.uniform(-s, s) for s in spans)
    one = (1.0, 1.0, 1.0)
    x, lr = r.uniform(-3000, 3000), r.choice((-1, 1))
    joints = [None] * 11
    height = (thigh + shin) * r.uniform(0.86, 0.99) - hip[1]
    joints[WAIST] = ((r.uniform(-9, 9), height, r.uniform(-30, 30)), turn(0.1, 0.45, 0.1), one)
    joints[PELVIS] = (turn(3, 5, 6), turn(0.3, 1.4, 0.2), one)
    for at, side in ((RHIP, 1), (LHIP, -1)):
        joints[at] = ((hip[0] * side, hip[1], hip[2]), (-math.pi / 2, 0.0, -math.pi / 2), one)
        joints[at + 1] = ((0.0, 0.0, 0.0), turn(0.9, 0.5, 0.75), one)
        joints[at + 2] = ((thigh, 0.0, 0.0), (0.0, 0.0, r.uniform(0.1, 1.9)), one)
        joints[at + 3] = ((shin, 1.3, 2.3), turn(0.4, 0.4, 0.4), one)
    slope = math.tan(math.radians(r.choice((-37.4, -18.5, -8.5, -0.02, 0.03, 3.0, 13.6, 21.1, 33.4, r.uniform(-37, 37)))))
    # A line of three pieces, the fighter in any of them; now and then it ends under him.
    bends = sorted(x + r.uniform(-260, 260) for _ in range(2))
    ends = (bends[0] - r.choice((900, 40)), bends[1] + r.choice((900, 40)))
    slopes = (r.uniform(-0.5, 0.5), slope, r.choice((0.0, r.uniform(-0.6, 0.6))))
    y = r.uniform(-300, 2600)
    floor = [(ends[0], y - slopes[0] * (bends[0] - ends[0])), (bends[0], y)]
    floor.append((bends[1], y + slopes[1] * (bends[1] - bends[0])))
    floor.append((ends[1], floor[-1][1] + slopes[2] * (ends[1] - bends[1])))
    x = min(max(x, ends[0]), ends[1])
    for a, b in zip(floor, floor[1:]):
        if a[0] <= x <= b[0]:
            y = a[1] + (x - a[0]) / (b[0] - a[0]) * (b[1] - a[1])
    joints[ROOT_] = ((x, y, 0.0), (0.0, lr * math.pi / 2, 0.0), (size,) * 3)
    return joints, floor, lr, shin, least


@pytest.fixture(scope='module')
def console(tmp_path_factory):
    return Console(*build(tmp_path_factory.mktemp('slope')))


def compare(console, joints, floor, lr, shin, least, **more):
    """How far the two put a knee and a foot apart, and how far they turn a hinge apart; and how far a foot moved."""
    blob = case(joints, (shin, shin), least, floor, lr, **more)
    ours, theirs = console.play(blob, 1), console.play(blob, 0)
    worst, moved = [0.0, 0.0, 0.0], 0.0
    for thigh in (RTHIGH, LTHIGH):
        a, b = (leg(joints, v, thigh, shin) for v in (ours, theirs))
        was = leg(joints, [j[1] for j in joints], thigh, shin)
        worst = [max(w, math.dist(p, q)) for w, p, q in zip(worst, a, b)]
        moved = max(moved, math.dist(b[1], was[1]))
    return worst, moved, ours, theirs


def spread(console, seed, count, kind=None, name=None):
    """The farthest that `count` fighters are from the source's: knee, foot, hinge; and how many moved a foot."""
    r, far, seen = random.Random(seed), [0.0, 0.0, 0.0], 0
    for _ in range(count):
        joints, floor, lr, shin, least = fighter(r, name)
        more = kind(r, joints) if kind else {}
        worst, moved, ours, theirs = compare(console, joints, floor, lr, shin, least, **more)
        far = [max(a, b) for a, b in zip(far, worst)]
        seen += moved > 1.0
    print('knee %.3f foot %.3f hinge %.5f, %d of %d moved a foot' % (*far, seen, count))
    return far, seen


def near(far, hinge=0.007):
    # A leg that is all but straight shows a tenth of a unit in the foot as one in the knee.
    return far[0] < 2.0 and far[1] < 1.1 and far[2] < hinge


def test_a_standing_fighters_feet(console):
    far, seen = spread(console, 23, 300)
    assert near(far) and seen > 180


def test_the_giant_s_feet(console):
    far, seen = spread(console, 29, 150, name='GDonkey')
    assert near(far) and seen > 80


def scaled(*which):
    def kind(r, joints):
        for k in which:
            joints[k] = (joints[k][0], joints[k][1], tuple(r.uniform(0.6, 1.5) for _ in range(3)))
        return {}
    return kind


def mirrored(r, joints):
    """Mr. Game & Watch turns so."""
    t, turn, s = joints[ROOT_]
    joints[ROOT_] = (t, turn, (s[0], s[1], -s[2]))
    return {}


def tilted(r, joints):
    """His last tick's tilt: a stance that puts the feet down and lies down has it still."""
    t, turn, s = joints[ROOT_]
    joints[ROOT_] = (t, (r.uniform(-0.6, 0.6), turn[1], 0.0), s)
    return {}


def loose(r, joints):
    """A knee that is turned about all its axes, and a thigh with a place of its own (Kirby, Samus)."""
    for k in (RSHIN, LSHIN):
        t, turn, s = joints[k]
        joints[k] = (t, (r.uniform(-0.6, 0.6), r.uniform(-0.6, 0.6), turn[2]), s)
    for k in (RTHIGH, LTHIGH):
        joints[k] = (tuple(r.uniform(-20, 20) for _ in range(3)), *joints[k][1:])
    return {}


def kicked(r, joints):
    """A stretched leg held out along the hip's z axis (Falco's low kick): the thigh's x and z turn about nearly one line,
    and the table's steps count there several times. Of ten legs one is 0.011 from the exact angle in the source, 0.009 here."""
    for k in (RTHIGH, LTHIGH):
        t, _, s = joints[k]
        joints[k] = (t, (r.uniform(-3, 3), r.choice((-1, 1)) * r.uniform(1.3, 1.52), r.uniform(-3, 3)), s)
        t, _, s = joints[k + 1]
        joints[k + 1] = (t, (0.0, 0.0, r.uniform(0.0, 0.5)), s)
    return {}


def hips(r, joints):
    """Hips that rest in another way than all fighters' do: nothing is kept of them."""
    for k in (RHIP, LHIP):
        t, turn, s = joints[k]
        joints[k] = (t, (turn[0] + r.uniform(-0.3, 0.3), r.uniform(-0.3, 0.3), turn[2] + r.uniform(-0.3, 0.3)), s)
    return {}


@pytest.mark.parametrize('kind', [scaled(WAIST), scaled(WAIST, PELVIS, RTHIGH, LTHIGH, RSHIN, LSHIN), mirrored, tilted, loose, kicked, hips,
                                  lambda r, joints: {'locks': 1}],
                         ids=['waist', 'body', 'mirrored', 'tilted', 'loose', 'kicked', 'hips', 'locks'])
def test_the_fighters_a_plain_pose_is_not(console, kind):
    far, seen = spread(console, 7, 60, kind)
    assert near(far, 0.015 if kind is kicked else 0.007) and seen > 30


def test_a_scaled_joint_on_the_lock_walk(console):
    """Bowser's breath. No node there: the joints' worlds give the leg."""
    kind = scaled(WAIST, RHIP, LTHIGH)
    far, seen = spread(console, 7, 60, lambda r, joints: {**kind(r, joints), 'locks': 1})
    assert far[1] < 2.0 and far[2] < 0.007 and seen > 30


def test_a_lying_fighter_tilts(console):
    r, tilts = random.Random(3), []
    for contour in (4, 4, 4, 7, 7, 7, 7, 7, 5, 6):
        joints, floor, lr, shin, least = fighter(r)
        worst, _, ours, theirs = compare(console, joints, floor, lr, shin, least, contour=contour)
        assert abs(ours[ROOT_][0] - theirs[ROOT_][0]) < 2e-4
        tilts.append(abs(theirs[ROOT_][0]) > 0.01)
        assert near(worst)                                      # his feet, before he tilts
        for thigh, bit in ((RTHIGH, 2), (LTHIGH, 1)):           # and a foot that is not asked for
            assert contour & bit or ours[thigh] == theirs[thigh] == case_angles(joints, thigh)
    assert sum(tilts) >= 6


def case_angles(joints, joint):
    return struct.unpack('<3f', struct.pack('<3f', *joints[joint][1]))


def test_nothing_moves_where_the_floor_is_level(console):
    r = random.Random(4)
    for _ in range(20):
        joints, floor, lr, shin, least = fighter(r)
        y = float(round(joints[ROOT_][0][1]))
        joints[ROOT_] = ((joints[ROOT_][0][0], y, 0.0), *joints[ROOT_][1:])
        ours = console.play(case(joints, (shin, shin), least, [(p[0], y) for p in floor], lr), 1)
        assert all(ours[k] == case_angles(joints, k) for k in (RTHIGH, RSHIN, LTHIGH, LSHIN))


def test_a_mistake_is_noticed(tmp_path):
    """The knee on the wrong side, a foot at the wrong height: neither passes."""
    for change in (('s = -ndsFtSlopeRoot();', 's = ndsFtSlopeRoot();'),
                   ('x = leg->foot[0] + ((rise * leg->up[0]) >> 8);', 'x = leg->foot[0] - ((rise * leg->up[0]) >> 8);')):
        far, _ = spread(Console(*build(tmp_path / str(len(change[1])), change)), 23, 12)
        assert not near(far)
