"""What the map's near question spares (src/port/reloc_backend_mp_near.c), against the sweeps themselves.

Since 24 December 2026 a floor or a ceiling is asked for by segment, not by its line's box, and the map step of a weapon
or an item that has nothing near it takes a short way (src/port/battleship_mpprocess_live_bridge.c). A wrong "nothing
near" lets something fall through a floor. So the console's code runs here in an emulated ARM (unicorn) on the original's
stages, the Race to the Finish and the boards of platforms among them, with their platforms moved, moving and off:

- every floor and ceiling sweep behind the question finds what it finds without one, to the bit: whether it hits, which
  line wins (the first of equals), where, its flags and its angle. The paths begin and end on lines, on ends that two
  lines share, a hair beside them, and anywhere.
- the source's own sweeps, compiled from the decompilation, hit the same lines. (On a sloped one's very end the two may
  part by a thousandth of a unit.)
- a whole step by the short way leaves what the source's mpProcessUpdateMain and its four tests leave, every field."""
import math
import pathlib
import random
import re
import struct
import subprocess
import sys

import pytest

unicorn = pytest.importorskip('unicorn')
from unicorn import arm_const as reg

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/stages'))
import check_collision_parity as parity

GCC = 'C:/devkitPro/devkitARM/bin/arm-none-eabi-'
DECOMP = ROOT / 'decomp/BattleShip-main/decomp/src'
pytestmark = pytest.mark.skipif(not (pathlib.Path(GCC + 'gcc.exe').exists() and DECOMP.exists()),
                                reason='needs devkitARM and the source tree')
STAGE, CASES, OUT, STACK, END = 0x10000000, 0x10020000, 0x10080000, 0x0e00f000, 0x0f000000
FLOOR, CEIL = 0, 1

# Every function the source's four AdjNew tests come to, and the step around them.
SOURCE = {
    'sys/vector.c': ('syVectorNorm3D',),
    'mp/mpcollision.c': ('mpCollisionGetLineDistanceFC', 'mpCollisionGetLineDistanceLR', 'mpCollisionGetFCCommon',
                         'mpCollisionGetFCCommonFloor', 'mpCollisionGetFCCommonCeil', 'mpCollisionGetFCAngle',
                         'mpCollisionCheckFloorSurfaceTilt', 'mpCollisionCheckFloorLineCollisionSame',
                         'mpCollisionCheckFloorLineCollisionDiff', 'mpCollisionCheckFCSurfaceFlat',
                         'mpCollisionCheckCeilSurfaceTilt', 'mpCollisionCheckCeilLineCollisionSame',
                         'mpCollisionCheckCeilLineCollisionDiff', 'mpCollisionCheckRWallLineCollisionSame',
                         'mpCollisionGetLRAngle', 'mpCollisionCheckRWallSurfaceTilt',
                         'mpCollisionCheckRWallLineCollisionDiff', 'mpCollisionCheckLRSurfaceFlat',
                         'mpCollisionCheckLWallLineCollisionSame', 'mpCollisionCheckLWallSurfaceTilt',
                         'mpCollisionCheckLWallLineCollisionDiff', 'mpCollisionGetLineTypeID',
                         'mpCollisionGetEdgeUnderRLineID', 'mpCollisionGetEdgeUnderLLineID', 'mpCollisionGetEdgeUpperRLineID',
                         'mpCollisionGetEdgeUpperLLineID', 'mpCollisionGetEdgeRightULineID', 'mpCollisionGetEdgeRightDLineID',
                         'mpCollisionGetEdgeLeftULineID', 'mpCollisionGetEdgeLeftDLineID', 'func_ovl2_800F8FFC'),
    'mp/mpprocess.c': ('mpProcessResetMultiWallCount', 'mpProcessSetMultiWallLineID', 'mpProcessUpdateMain',
                       'mpProcessCheckTestLWallCollisionAdjNew', 'mpProcessCheckTestRWallCollisionAdjNew',
                       'mpProcessCheckTestCeilCollisionAdjNew', 'mpProcessCheckTestFloorCollisionAdjNew',
                       'mpProcessRunFloorCollisionAdjNewNULL'),
    'wp/wpmap.c': ('wpMapProcAllCheckCollEnd',),
}
DATA = ('gMPCollisionGeometry', 'gMPCollisionVertexData', 'gMPCollisionVertexIDs', 'gMPCollisionVertexLinks',
        'sMPProcessMultiWallCollidesNum', 'sMPProcessMultiWallCollideLineIDs')
CONFIG = '''#pragma once
#define NDS_JOINT_RESIDENT 1
#define NDS_DIAG(x) ((void)0)
'''
# What the map slices use of the slices before them, and what the import and the bridge ask of others.
SHARED = '''
static u32 sNdsMPPlatformStamp = 1u, sNdsMPPlatformSeen;
static const GObj *sNdsMPPlatformGObj;
static FTStruct sNdsFighterStructPool[2];
sb32 ndsBattlePlayableRuntimeEnabled(void);
'''
DRIVER = r'''
#include <nds/nds_mp_step.h>
typedef sb32 (*Sweep)(Vec3f *, Vec3f *, Vec3f *, s32 *, u32 *, Vec3f *);
typedef sb32 (*Step)(MPCollData *, GObj *, u32);
typedef struct { s32 hit, line; u32 flags; f32 at[2], angle[2]; } Found;
typedef struct { f32 prev[2], move[2], speed[2], box[4]; u32 masks[2], tic, flags; } StepCase;
typedef struct { u32 shortcut, wrong; s32 result; f32 at[2]; } StepOut;

extern MPGeometryData *source_gMPCollisionGeometry;
extern MPVertexPosContainer *source_gMPCollisionVertexData;
extern MPVertexArray *source_gMPCollisionVertexIDs;
extern MPVertexLinks *source_gMPCollisionVertexLinks;
#define SWEEPS(name) sb32 name(Vec3f *, Vec3f *, Vec3f *, s32 *, u32 *, Vec3f *);
SWEEPS(source_mpCollisionCheckFloorLineCollisionSame) SWEEPS(source_mpCollisionCheckFloorLineCollisionDiff)
SWEEPS(source_mpCollisionCheckCeilLineCollisionSame) SWEEPS(source_mpCollisionCheckCeilLineCollisionDiff)
sb32 source_mpProcessUpdateMain(MPCollData *, Step, GObj *, u32);
sb32 source_wpMapProcAllCheckCollEnd(MPCollData *, GObj *, u32);

/* The words others define. */
MPGroundData *gMPCollisionGroundData; MPYakumonoDObj *gMPCollisionYakumonoDObjs; MPGeometryData *gMPCollisionGeometry;
MPVertexInfoContainer *gMPCollisionVertexInfo; MPLineGroup gMPCollisionLineGroups[nMPLineKindEnumCount];
Vec3f *gMPCollisionSpeeds; s32 gMPCollisionLinesNum; u16 gMPCollisionUpdateTic;
volatile u32 gNdsTaskmanHeapGeneration;
typeof(gNdsCollisionRuntimeDiagnostics) gNdsCollisionRuntimeDiagnostics;
void syDebugPrintf(const char *s, ...) { (void)s; }
void scManagerRunPrintGObjStatus(void) { }
unsigned int ndsDtcmHotStackRun(unsigned int (*f)(void *), void *arg) { return f(arg); }
static u32 sHeap[0x4000], sUsed;
void *syTaskmanMalloc(size_t size, u32 align) { void *p = &sHeap[sUsed]; (void)align; sUsed += (size + 3) / 4; return p; }

static MPGeometryData sPort, sSource;
static MPGroundData sGround;
static MPYakumonoDObj sPlatforms;
static DObj sDObj[NDS_MP_YAKUMONO_DOBJ_SLOTS];
static Vec3f sSpeed[NDS_MP_YAKUMONO_DOBJ_SLOTS];

/* A stage: how many groups, then where its four arrays are as the loader leaves them and as the N64 has them. */
u32 set_stage(const u32 *h)
{
    const u8 *b = (const u8 *)h;
    u32 i;

    ndsMPCollisionInvalidateTopology();
    gNdsTaskmanHeapGeneration++; sUsed = 0;
    memset(&sPort, 0, sizeof(sPort)); memset(&sSource, 0, sizeof(sSource));
    *(u32 *)&sPort = h[0] << 16;
    sPort.vertex_data = (void *)(b + h[1]); sPort.vertex_id = (void *)(b + h[2]);
    sPort.vertex_links = (void *)(b + h[3]); sPort.line_info = (void *)(b + h[4]);
    sSource.yakumono_count = h[0]; sSource.line_info = (void *)(b + h[8]);
    source_gMPCollisionVertexData = (void *)(b + h[5]); source_gMPCollisionVertexIDs = (void *)(b + h[6]);
    source_gMPCollisionVertexLinks = (void *)(b + h[7]); source_gMPCollisionGeometry = &sSource;
    for (i = 0; i < NDS_MP_YAKUMONO_DOBJ_SLOTS; i++) {
        memset(&sDObj[i], 0, sizeof(sDObj[i])); memset(&sSpeed[i], 0, sizeof(sSpeed[i]));
        sPlatforms.dobjs[i] = &sDObj[i];
    }
    gMPCollisionGroundData = &sGround; gMPCollisionYakumonoDObjs = &sPlatforms; gMPCollisionSpeeds = sSpeed;
    gMPCollisionGeometry = &sPort;
    ndsMPCollisionEnsureLineGroups();
    sNdsMPPlatformStamp++;
    return ndsMPNearReady() ? sNdsMPSlopes.first[gMPCollisionLinesNum] : ~0u;
}

/* The platforms as a tick leaves them: status, place and last step, one a group's yakumono. */
void set_platforms(const s32 *p, u32 n)
{
    for (; n != 0; n--, p += 6) {
        DObj *d = &sDObj[p[0]];
        d->user_data.s = p[1];
        memcpy(&d->translate.vec.f, &p[2], 8); memcpy(&sSpeed[p[0]], &p[4], 8);
    }
    sNdsMPPlatformStamp++;
}

static sb32 whole_floor_same(Vec3f *p, Vec3f *t, Vec3f *l, s32 *s, u32 *f, Vec3f *a) { return ndsStageMPSweepFloorLoopSweep(p, t, l, s, f, a, FALSE, NULL); }
static sb32 whole_floor_diff(Vec3f *p, Vec3f *t, Vec3f *l, s32 *s, u32 *f, Vec3f *a) { return ndsStageMPSweepFloorLoopSweep(p, t, l, s, f, a, TRUE, NULL); }
static sb32 whole_ceil_same(Vec3f *p, Vec3f *t, Vec3f *l, s32 *s, u32 *f, Vec3f *a) { return ndsStageMPCeilFloorLoopSweep(p, t, l, s, f, a, FALSE, NULL); }
static sb32 whole_ceil_diff(Vec3f *p, Vec3f *t, Vec3f *l, s32 *s, u32 *f, Vec3f *a) { return ndsStageMPCeilFloorLoopSweep(p, t, l, s, f, a, TRUE, NULL); }

static void find(Sweep sweep, const f32 *q, Found *out)
{
    Vec3f from = { q[0], q[1], 0.0F }, to = { q[2], q[3], 0.0F }, at = { 0 }, angle = { 0 };
    s32 line = -1; u32 flags = 0;

    out->hit = sweep(&from, &to, &at, &line, &flags, &angle);
    if (!out->hit) { memset(&at, 0, sizeof(at)); memset(&angle, 0, sizeof(angle)); line = -1; flags = 0; }
    out->line = line; out->flags = flags; out->at[0] = at.x; out->at[1] = at.y; out->angle[0] = angle.x; out->angle[1] = angle.y;
}

/* `n` paths: behind the question, without it, and by the source; how many the question passed over. */
u32 sweeps(const f32 (*q)[4], u32 n, u32 way, Found (*out)[3])
{
    static const Sweep asked[4] = { mpCollisionCheckFloorLineCollisionSame, mpCollisionCheckFloorLineCollisionDiff,
                                    mpCollisionCheckCeilLineCollisionSame, mpCollisionCheckCeilLineCollisionDiff };
    static const Sweep whole[4] = { whole_floor_same, whole_floor_diff, whole_ceil_same, whole_ceil_diff };
    static const Sweep source[4] = { source_mpCollisionCheckFloorLineCollisionSame, source_mpCollisionCheckFloorLineCollisionDiff,
                                     source_mpCollisionCheckCeilLineCollisionSame, source_mpCollisionCheckCeilLineCollisionDiff };
    u32 passed = 0;

    for (; n != 0; n--, q++, out++) {
        Vec3f from = { (*q)[0], (*q)[1], 0.0F }, to = { (*q)[2], (*q)[3], 0.0F };
        NDSMPNearBox box;
        passed += ndsMPNearSegment(&from, &to, (way < 2) ? nMPLineKindFloor : nMPLineKindCeil, way & 1, &box) == 0;
        find(asked[way], *q, &(*out)[0]); find(whole[way], *q, &(*out)[1]); find(source[way], *q, &(*out)[2]);
    }
    return passed;
}

static u32 sTests;
/* wpMapProcAllCheckCollEnd with the console's tests. */
static sb32 port_step(MPCollData *c, GObj *g, u32 f)
{
    (void)g; (void)f; sTests++;
    if (mpProcessCheckTestLWallCollisionAdjNew(c) != FALSE) c->is_coll_end = TRUE;
    if (mpProcessCheckTestRWallCollisionAdjNew(c) != FALSE) c->is_coll_end = TRUE;
    if (mpProcessCheckTestCeilCollisionAdjNew(c) != FALSE) c->is_coll_end = TRUE;
    if (mpProcessRunFloorCollisionAdjNewNULL(c) != FALSE) c->is_coll_end = TRUE;
    return c->is_coll_end;
}

/* `n` steps, by the short way where the console takes it and by the source's; `wrong`: the first byte that differs. */
void steps(const StepCase *s, u32 n, StepOut *out)
{
    static MPCollData c[2]; static Vec3f at[2];
    u32 i, k;

    gMPCollisionUpdateTic = 7;
    for (; n != 0; n--, s++, out++) {
        s32 result[2];
        for (i = 0; i < 2; i++) {
            memset(&c[i], 0, sizeof(c[i]));
            c[i].pos_prev = (Vec3f){ s->prev[0], s->prev[1], 0.0F };
            at[i] = (Vec3f){ s->prev[0] + s->move[0], s->prev[1] + s->move[1], 0.0F };
            c[i].pos_diff = (Vec3f){ at[i].x - c[i].pos_prev.x, at[i].y - c[i].pos_prev.y, 0.0F };
            c[i].vel_speed = (Vec3f){ s->speed[0], s->speed[1], 0.0F };
            memcpy(&c[i].map_coll, s->box, 16);
            c[i].mask_prev = s->masks[0]; c[i].mask_curr = s->masks[1]; c[i].mask_unk = s->masks[0] >> 16; c[i].mask_stat = s->masks[1] >> 16;
            c[i].update_tic = s->tic; c[i].floor_line_id = c[i].ceil_line_id = c[i].lwall_line_id = c[i].rwall_line_id = -1;
            c[i].p_translate = &at[i]; c[i].p_map_coll = &c[i].map_coll;
        }
        sTests = 0;
        result[0] = ndsMPProcessUpdateFree(&c[0], port_step, NULL, s->flags);
        out->shortcut = (sTests == 0);
        result[1] = source_mpProcessUpdateMain(&c[1], source_wpMapProcAllCheckCollEnd, NULL, s->flags);
        c[1].p_translate = c[0].p_translate; c[1].p_map_coll = c[0].p_map_coll;
        out->wrong = 0; out->result = result[1]; out->at[0] = at[1].x; out->at[1] = at[1].y;
        for (k = 0; k < sizeof(c[0]); k++) if (((u8 *)&c[0])[k] != ((u8 *)&c[1])[k]) { out->wrong = k + 1; break; }
        if (memcmp(&at[0], &at[1], sizeof(at[0])) != 0) out->wrong = 0x1000;
        if ((result[0] != FALSE) != (result[1] != FALSE)) out->wrong = 0x2000;
    }
}
'''
LAYOUT = '''ENTRY(sweeps)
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


def source_unit(own=()):
    """The source's functions and the words they keep, each named source_... `own`: (type, name) of words it shall not
    share with ours."""
    names = [n for group in SOURCE.values() for n in group] + list(DATA) + [n for _, n in own]
    head = ['#include <ft/fighter.h>', '#include <mp/map.h>', '#include <wp/weapon.h>', '#include <macros.h>',
            '#include <nds/nds_mpprocess_source.h>', 'void scManagerRunPrintGObjStatus(void);', 'void syDebugPrintf(const char *, ...);',
            'float sqrtf(float);'] + [f'#define {n} source_{n}' for n in names]
    head += ['MPGeometryData *gMPCollisionGeometry; MPVertexPosContainer *gMPCollisionVertexData;',
             'MPVertexArray *gMPCollisionVertexIDs; MPVertexLinks *gMPCollisionVertexLinks;',
             's32 sMPProcessMultiWallCollidesNum, sMPProcessMultiWallCollideLineIDs[5];', *(f'{t} {n};' for t, n in own)]
    body = []
    for file, wanted in SOURCE.items():
        text = (DECOMP / file).read_text(encoding='utf-8', errors='replace')
        for name in wanted:
            found = re.findall(r'^(?:\w+[ *]+)+%s\((?:[^;{]*?)\)[^\n]*\n\{.*?^\}' % name, text, re.M | re.S)
            assert len(found) == 1, (name, len(found))
            head.append(found[0].split('\n{')[0].split('//')[0].replace('\n', ' ') + ';')
            body.append(found[0])
    return '\n'.join(head + body)


def console_unit(change=None):
    """The map slices behind the declarations their unit begins with, and the driver."""
    scene = (ROOT / 'src/port/scene_backend.c').read_text(encoding='utf-8')
    whole = (ROOT / 'src/port/reloc_backend.c').read_text(encoding='utf-8')
    unit = '\n'.join(re.findall(r'^#include <[^\n]*', scene, re.M)) + '\n#include <nds/nds_ft_pose.h>\n'
    unit += whole[:whole.index('#include "reloc_backend_')] + SHARED
    for part in ('collision', 'lines', 'near', 'walls', 'floors'):
        text = (ROOT / f'src/port/reloc_backend_mp_{part}.c').read_text(encoding='utf-8')
        if change is not None and part == 'near':
            assert text.count(change[0]) == 1
            text = text.replace(*change)
        unit += text
    return unit + DRIVER


def build(folder, change=None, more='', keep=(), own=()):
    """`more`: further C behind the driver, with the functions of it to `keep`; `own`: see source_unit."""
    folder.mkdir(parents=True, exist_ok=True)
    for name, text in {'console.c': console_unit(change) + more, 'source.c': source_unit(own), 'nds_build_config.h': CONFIG,
                       'nds_scene_harness_config.h': '', 'nds_p4_contents.generated.h': '#define NDS_P4_CONTENT_ROWS(X)\n',
                       'layout.ld': LAYOUT}.items():
        (folder / name).write_text(text, encoding='utf-8')
    flags = ['-std=gnu11', '-O2', '-ffunction-sections', '-fdata-sections', '-march=armv5te', '-mtune=arm946e-s', '-w', '-mthumb',
             '-Wno-error=int-conversion', '-Wno-error=incompatible-pointer-types', f'-I{folder}', '-D_LANGUAGE_C', '-DSSB64_TARGET_NDS',
             '-DREGION_US', '-DAVOID_UB', '-DARM9', '-D__NDS__', f'-I{ROOT}/include', f'-I{ROOT}/src', f'-I{DECOMP}', f'-I{DECOMP}/sys',
             f'-I{ROOT}/decomp/BattleShip-main/decomp', '-IC:/devkitPro/calico/include', '-IC:/devkitPro/libnds/include',
             '-include', folder / 'nds_build_config.h']
    objects = []
    for unit in (folder / 'console.c', folder / 'source.c', ROOT / 'src/import/battleship_mpprocess.c',
                 ROOT / 'src/port/battleship_mpprocess_live_bridge.c', ROOT / 'src/import/battleship_sys_utils.c'):
        objects.append(folder / (unit.name + '.o'))
        run(GCC + 'gcc', *flags, '-c', unit, '-o', objects[-1])
    elf = folder / 't.elf'
    run(GCC + 'gcc', '-march=armv5te', '-mthumb', '-nostartfiles', '-T', folder / 'layout.ld', '-Wl,--gc-sections',
        *(f'-Wl,-u,{n}' for n in ('set_stage', 'set_platforms', 'steps', *keep)), '-Wl,--no-warn-rwx-segments', *objects, '-o', elf, '-lgcc', '-lc', '-lm', '-lgcc')
    names = {l.split()[2]: int(l.split()[0], 16) for l in run(GCC + 'nm', elf).splitlines() if len(l.split()) == 3}
    return elf.read_bytes(), names


class Console:
    """The emulated ARM with the two math units."""

    def __init__(self, elf, names):
        self.names, self.mu = names, unicorn.Uc(unicorn.UC_ARCH_ARM, unicorn.UC_MODE_ARM)
        mu = self.mu
        mu.ctl_set_cpu_model(reg.UC_CPU_ARM_946)
        for at, size in ((0x02000000, 0x400000), (0x0e000000, 0x10000), (END, 0x1000), (STAGE, 0x100000)):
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

    def call(self, name, *args):
        mu = self.mu
        for r, v in zip((reg.UC_ARM_REG_R0, reg.UC_ARM_REG_R1, reg.UC_ARM_REG_R2, reg.UC_ARM_REG_R3), args):
            mu.reg_write(r, v)
        mu.reg_write(reg.UC_ARM_REG_SP, STACK)
        mu.reg_write(reg.UC_ARM_REG_LR, END)
        mu.emu_start(self.names[name] | 1, END)
        return mu.reg_read(reg.UC_ARM_REG_R0) & 0xffffffff


class Stage:
    """A stage's lines, as the console's loader leaves its file (each word turned) and as the N64 has it."""

    def __init__(self, path):
        g = parity.parse_source_geometry(path)
        self.name, self.groups, self.lines = path.stem, g.line_infos, []
        for a, n in g.vertex_links:
            self.lines.append([g.vertices[i][:2] for i in g.vertex_ids[a:a + n]])
        self.kind, self.yakumono = [None] * len(self.lines), [0] * len(self.lines)
        for info in g.line_infos:
            for kind in range(4):
                for line in range(info[1 + 2 * kind], info[1 + 2 * kind] + info[2 + 2 * kind]):
                    self.kind[line], self.yakumono[line] = kind, info[0]
        arrays = ([v & 0xffff for p in g.vertices for v in p], list(g.vertex_ids), [v for p in g.vertex_links for v in p],
                  [v for p in g.line_infos for v in p])
        blobs, at = [], 36
        for turned in (True, False):
            for a in arrays:
                a = a + [0] * (len(a) % 2)
                if turned:
                    a = [a[i ^ 1] for i in range(len(a))]
                blobs.append(struct.pack(f'<{len(a)}H', *a))
        offsets = []
        for b in blobs:
            offsets.append(at)
            at += len(b)
        self.blob = struct.pack('<9I', g.yakumono_count, *offsets) + b''.join(blobs)


def stages():
    out = []
    for path in sorted((DECOMP / 'relocData').glob('*File2.c')):
        if 'MPGeometryData ' in path.read_text(encoding='utf-8', errors='replace'):
            try:
                out.append(Stage(path))
            except parity.CollisionCheckError:
                pass                                        # one bonus board, whose arrays the parser does not know
    return out


STAGES = stages()


@pytest.fixture(scope='module')
def console(tmp_path_factory):
    return Console(*build(tmp_path_factory.mktemp('near')))


def platforms(r, stage, quiet=False):
    """Each group's platform: at rest, moved, moving or off. {yakumono: (status, x, y, step x, step y)}"""
    out = {}
    for info in stage.groups:
        way = 0 if quiet else r.choice((0, 1, 1, 2, 3))
        x, y = (0.0, 0.0) if way == 0 else (r.uniform(-400, 400), r.uniform(-400, 400))
        sx, sy = (r.choice((0.0, r.uniform(-30, 30))) for _ in range(2)) if way in (1, 3) else (0.0, 0.0)
        out[info[0]] = ((0, 1, 2, 3)[way], x, y, sx, sy)
    return out


def near_a_line(r, stage, held, kinds):
    """A point on a line of one of `kinds`, where its platform holds it: on an end, in between, or a little off."""
    line = r.choice([i for i, k in enumerate(stage.kind) if k in kinds])
    v = stage.lines[line]
    k = r.randrange(max(1, len(v) - 1))
    a, b = v[k], v[min(k + 1, len(v) - 1)]
    t = r.choice((0.0, 0.0, 1.0, 1.0, 0.5, r.random(), r.random()))
    _, x, y, _, _ = held[stage.yakumono[line]]
    dx, dy = (r.choice((0.0, 0.0, 0.0005, -0.0005, 0.01, -0.01, r.uniform(-3, 3), r.uniform(-80, 80))) for _ in range(2))
    return a[0] + t * (b[0] - a[0]) + x + dx, a[1] + t * (b[1] - a[1]) + y + dy


def step_by(r):
    """How far a tick goes: along an axis, by a hair, or anywhere."""
    span = r.choice((0.3, 4, 30, 30, 60, 120, 240))
    return tuple(r.choice((0.0, r.uniform(-span, span), r.uniform(-span, span), r.choice((-1, 1)) * 0.004)) for _ in range(2))


def ask_sweeps(console, r, stage, count, way):
    """`count` paths by way 0 to 3 (floor, floor of the tick's first step, ceiling, likewise)."""
    held = platforms(r, stage, quiet=r.random() < 0.3)
    console.mu.mem_write(CASES, b''.join(struct.pack('<2i4f', k, *v) for k, v in held.items()))
    console.call('set_platforms', CASES, len(held))
    paths = []
    for _ in range(count):
        x, y = near_a_line(r, stage, held, (way // 2,) if (way // 2) in stage.kind else (0, 1, 2, 3))
        dx, dy = step_by(r)
        part = r.choice((0.0, 0.0, 0.5, 1.0, r.random()))   # the point is where the path begins, ends or passes
        paths.append((x - part * dx, y - part * dy, x + (1 - part) * dx, y + (1 - part) * dy))
    console.mu.mem_write(CASES, b''.join(struct.pack('<4f', *p) for p in paths))
    passed = console.call('sweeps', CASES, count, way, OUT)
    raw = bytes(console.mu.mem_read(OUT, 84 * count))
    return paths, [[raw[84 * i + 28 * k:84 * i + 28 * k + 28] for k in range(3)] for i in range(count)], passed, held


def level_at(stage, held, line, path):
    """Whether what of the line is nearest to where the path begins is level."""
    _, x, y, _, _ = held[stage.yakumono[line]]
    v = stage.lines[line]
    k = min(range(len(v) - 1), key=lambda k: min(math.dist(path[:2], (p[0] + x, p[1] + y)) for p in v[k:k + 2]))
    return v[k][1] == v[k + 1][1]


def test_a_path_beside_a_level_line_stays_beside_it(console):
    """Until 24 December 2026 the port put a point back on a floor whose end it had left: it asked where the path crosses
    the floor's height, laid off backward where the path begins within 0.001 past it, but not whether the path comes over
    the floor at all (mpCollisionCheckFCSurfaceFlat, mpcollision.c:1123)."""
    stage = next(s for s in STAGES if s.name == '104_StagePupupuFile2')
    console.mu.mem_write(STAGE, stage.blob)
    console.call('set_stage', STAGE)
    console.mu.mem_write(CASES, struct.pack('<2i4f', stage.groups[0][0], 0, 0, 0, 0, 0))
    console.call('set_platforms', CASES, 1)
    # Beside Dream Land's left platform (its right end is (-951, 904)), past it by a hair; the same over it; and the
    # underside of the island, whose left end is (-1972, -1072), from below.
    for way, path, line in ((1, (-950.7266, 903.9995, -869.0982, 903.9955), -1), (1, (-951.5, 903.9995, -869.0982, 903.9955), 2),
                            (3, (-1972.0005, -1071.9995, -1974.0199, -1071.9955), -1), (3, (-1971.0, -1071.9995, -1974.0, -1071.9955), 4)):
        console.mu.mem_write(CASES, struct.pack('<4f', *path))
        console.call('sweeps', CASES, 1, way, OUT)
        raw = bytes(console.mu.mem_read(OUT, 84))
        assert [struct.unpack_from('<2i', raw, 28 * k) for k in range(3)] == [(line >= 0, line)] * 3


def test_a_sweep_finds_the_same_behind_the_question(console):
    r = random.Random(24)
    asked = passed = hits = other = 0
    for stage in STAGES:
        console.mu.mem_write(STAGE, stage.blob)
        assert console.call('set_stage', STAGE) != 0xffffffff, stage.name
        for turn in range(12):
            way = turn % 4
            paths, found, p, held = ask_sweeps(console, r, stage, 100, way)
            asked, passed = asked + len(paths), passed + p
            for path, (behind, whole, source) in zip(paths, found):
                assert behind == whole, (stage.name, way, path, held, struct.unpack('<2iI4f', behind), struct.unpack('<2iI4f', whole))
                hits += whole[0]
                if whole[:8] != source[:8]:
                    line = struct.unpack('<2i', (whole if whole[0] else source)[:8])[1]
                    assert not level_at(stage, held, line, path), (stage.name, way, path, held)
                    other += 1
    print(f'{asked} sweeps on {len(STAGES)} stages, {hits} hit a line, the question passed over {passed}; '
          f'{other} times, by a hair, the source has another line')
    assert hits > asked // 12 and passed > asked // 4 and other < hits // 200


def ask_steps(console, r, stage, count):
    held = platforms(r, stage, quiet=r.random() < 0.3)
    console.mu.mem_write(CASES, b''.join(struct.pack('<2i4f', k, *v) for k, v in held.items()))
    console.call('set_platforms', CASES, len(held))
    data, cases = b'', []
    for _ in range(count):
        x, y = near_a_line(r, stage, held, (0, 1, 2, 3))
        off = r.choice((0, 40, 40, 120, 120, 300))
        x, y = x + r.uniform(-off, off), y + r.uniform(-off, off)
        box = r.choice(((30.0, 0.0, -30.0, 30.0), (100.0, 50.0, 0.0, 40.0), (10.0, 0.0, -10.0, 10.0), (0.0, 0.0, 0.0, 0.0)))
        move, speed = step_by(r), r.choice(((0.0, 0.0), (0.0, 0.0), (0.0, 0.0), step_by(r)))
        masks = (r.choice((0, 0x801)), r.choice((0, 0, 0x20)) | (r.choice((0, 0x8421)) << 16))
        tic, flags = r.choice((6, 6, 7)), 0
        case = (x, y, *move, *speed, *box, *masks, tic, flags)
        cases.append(case)
        data += struct.pack('<10f4I', *case)
    console.mu.mem_write(CASES, data)
    console.call('steps', CASES, count, OUT)
    return cases, list(struct.iter_unpack('<2Ii2f', bytes(console.mu.mem_read(OUT, 20 * count)))), held


def test_a_whole_step_leaves_what_the_source_leaves(console):
    r = random.Random(12)
    total = short = met = 0
    for stage in STAGES:
        console.mu.mem_write(STAGE, stage.blob)
        console.call('set_stage', STAGE)
        for _ in range(4):
            cases, out, held = ask_steps(console, r, stage, 100)
            for case, (shortcut, wrong, result, x, y) in zip(cases, out):
                assert not (shortcut and wrong), (stage.name, case, held, hex(wrong), result, x, y)
                total, short, met = total + 1, short + shortcut, met + (result != 0)
    print(f'{total} steps, {short} by the short way, {met} met a line')
    assert short > total // 3 and met > total // 12


def test_a_mistake_is_noticed(tmp_path):
    """A corner of the path taken for another: a floor is passed over that is hit."""
    console = Console(*build(tmp_path, ('if (slope->dy < 0)', 'if (slope->dy > 0)')))
    with pytest.raises(AssertionError):
        test_a_sweep_finds_the_same_behind_the_question(console)
