"""Where a caught or thrown fighter hangs (func_ovl0_800C9A38, by which ftcommoncapturepulled.c:19 places him).

The source takes the matrix of the holder's hand with every scale on the way to it left out, so that a fighter hangs from
the hand by his own size. Until 25 December 2026 ours was the plain world matrix, which is what the Japanese version of the
game does: under Donkey Kong (size 1.25) he hung a quarter too far from the hand, under Mario an eighth, under Giant Donkey
Kong twice as far. The shim's function runs here in an emulated ARM beside the source's, on random skeletons."""
import math
import pathlib
import random
import struct
import sys

import pytest

pytest.importorskip('unicorn')

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / 'scripts/stages'), str(ROOT / 'scripts/menus')]
import test_near_lines as near
from source_test_helpers import function

pytestmark = near.pytestmark
JOINTS = 5
GM = ('gmCollisionCopyMatrix', 'gmCollisionTransformMatrixAll', 'gmCollisionSetMatrixNcs', 'gmCollisionGetWorldPosition',
      'func_ovl2_800ED490', 'gmCollisionSetInvertMatrix', 'func_ovl2_800EDBA4', 'func_ovl2_800EDA0C')
HEAD = r'''
#include <ft/fighter.h>
#include <sys/objman.h>
#include <macros.h>
#include <string.h>
f32 sqrtf(f32); f32 sinf(f32); f32 cosf(f32); f32 asinf(f32); f32 atan2f(f32, f32);
#define lbCommonSin sinf
#define lbCommonCos cosf
#define syUtilsArcSin asinf
#define syUtilsArcTan2 atan2f
void syDebugPrintf(const char *s, ...) { (void)s; } void scManagerRunPrintGObjStatus(void) { }
FTStruct *ftGetStruct(GObj *gobj) { return gobj->user_data.p; }
'''
DRIVER = r'''
enum { JOINTS = 5 };
typedef struct { GObj gobj; DObj dobj[JOINTS]; FTParts parts[JOINTS]; FTStruct fighter; } Body;
static Body holder, held; static FTAttributes attr;
static const f32 (*sPose)[9];
static void body(Body *b, const f32 (*joint)[9], u32 locks)
{
    u32 i;
    memset(b, 0, sizeof(*b)); b->gobj.obj = &b->dobj[0]; b->gobj.user_data.p = &b->fighter; b->fighter.attr = &attr; b->fighter.is_use_animlocks = locks;
    for (i = 0; i < JOINTS; i++) {
        DObj *d = &b->dobj[i];
        d->parent_gobj = &b->gobj; d->parent = i ? &b->dobj[i - 1] : DOBJ_PARENT_NULL; d->user_data.p = &b->parts[i]; b->fighter.joints[i] = d;
        memcpy(&d->translate.vec.f, joint[i], 12); memcpy(&d->rotate.vec.f, joint[i] + 3, 12); memcpy(&d->scale.vec.f, joint[i] + 6, 12);
    }
    b->dobj[0].child = &b->dobj[1];
}
/* `out`: his place by ours, by the source's; both matrices' first three columns. */
void hang(const f32 *pose, u32 locks, u32 joint, f32 *out)
{
    u32 who, r, c;
    for (who = 0; who < 2; who++) {
        Mtx44f m; Vec3f at; const DObj *hung;
        body(&holder, (const void *)pose, locks); body(&held, (const void *)(pose + 9 * JOINTS), 0);
        if (who == 0) func_ovl0_800C9A38(m, &holder.dobj[joint]); else source_func_ovl0_800C9A38(m, &holder.dobj[joint]);
        hung = &held.dobj[1];
        at.x = -hung->translate.vec.f.x * held.dobj[0].scale.vec.f.x; at.y = -hung->translate.vec.f.y * held.dobj[0].scale.vec.f.y; at.z = -hung->translate.vec.f.z * held.dobj[0].scale.vec.f.z;
        gmCollisionGetWorldPosition(m, &at); memcpy(out + 3 * who, &at, 12);
        for (r = 0; r < 4; r++) for (c = 0; c < 3; c++) out[6 + 12 * who + 3 * r + c] = m[r][c];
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


@pytest.fixture(scope='module')
def console(tmp_path_factory):
    folder = tmp_path_factory.mktemp('held')
    gm = (near.DECOMP / 'gm/gmcollision.c').read_text(encoding='utf-8')
    lb = (near.DECOMP / 'lb/lbcommon.c').read_text(encoding='utf-8')
    shim = (ROOT / 'src/port/reloc_backend_shims_fighter_status.c').read_text(encoding='utf-8')
    theirs = [function(gm, n) for n in GM]
    ours = ([function(shim, 'ndsLBCommonRowInverse')] if 'ndsLBCommonRowInverse' in shim else []) + [function(shim, 'func_ovl0_800C9A38')]
    unit = HEAD + '\n'.join(f[:f.index('{')].strip() + ';' for f in theirs) + '\n' + '\n'.join(theirs + ours)
    unit += '\n' + function(lb, 'func_ovl0_800C9A38').replace('func_ovl0_800C9A38', 'source_func_ovl0_800C9A38', 1) + DRIVER
    for name, text in {'held.c': unit, 'nds_build_config.h': near.CONFIG, 'layout.ld': near.LAYOUT}.items():
        (folder / name).write_text(text, encoding='utf-8')
    near.run(near.GCC + 'gcc', '-std=gnu11', '-O2', '-ffunction-sections', '-fdata-sections', '-march=armv5te', '-w', '-mthumb', f'-I{folder}', '-D_LANGUAGE_C',
             '-DSSB64_TARGET_NDS', '-DREGION_US', '-DAVOID_UB', '-DARM9', '-D__NDS__', f'-I{ROOT}/include', f'-I{near.DECOMP}', f'-I{near.DECOMP}/sys',
             '-IC:/devkitPro/calico/include', '-IC:/devkitPro/libnds/include', '-include', folder / 'nds_build_config.h', '-c', folder / 'held.c', '-o', folder / 'held.o')
    elf = folder / 'held.elf'
    near.run(near.GCC + 'gcc', '-march=armv5te', '-mthumb', '-nostartfiles', '-T', folder / 'layout.ld', '-Wl,--gc-sections', '-Wl,-u,hang',
             '-Wl,--no-warn-rwx-segments', folder / 'held.o', '-o', elf, '-lm', '-lc', '-lgcc', '--specs=nosys.specs')
    names = {l.split()[2]: int(l.split()[0], 16) for l in near.run(near.GCC + 'nm', elf).splitlines() if len(l.split()) == 3}
    return near.Console(elf.read_bytes(), names)


def skeleton(r, size, bent):
    """The root turned to one side, then joints anywhere; `bent`: they have scales of their own, as some motions give them."""
    joints = [(r.uniform(-3000, 3000), r.uniform(-500, 2000), 0, 0, r.choice((1, -1)) * math.pi / 2, 0, size, size, size)]
    for _ in range(JOINTS - 1):
        scale = [r.uniform(0.6, 1.6) for _ in range(3)] if bent else (1, 1, 1)
        joints.append((r.uniform(-60, 60), r.uniform(20, 220), r.uniform(-60, 60), *(r.uniform(-1.5, 1.5) for _ in range(3)), *scale))
    return [v for j in joints for v in j]


@pytest.mark.parametrize('size', (1.0, 1.12, 1.25, 2.0, 0.91), ids=('Fox', 'Mario', 'Donkey Kong', 'Giant Donkey Kong', 'Kirby'))
@pytest.mark.parametrize('locks', (0, 1), ids=('', 'locks'))
@pytest.mark.parametrize('bent', (False, True), ids=('', 'scaled joints'))
def test_he_hangs_where_the_source_hangs_him(console, size, locks, bent):
    r = random.Random(int(size * 100) + locks)
    for _ in range(40):
        pose = skeleton(r, size, bent and not locks) + skeleton(r, r.choice((0.91, 1.0, 1.25)), False)
        console.mu.mem_write(near.CASES, struct.pack(f'<{len(pose)}f', *pose))
        joint = r.choice((0, 2, JOINTS - 1))
        console.call('hang', near.CASES, locks, joint, near.OUT)
        out = struct.unpack('<30f', console.mu.mem_read(near.OUT, 120))
        assert math.dist(out[:3], out[3:6]) < 0.01
        assert max(abs(a - b) for a, b in zip(out[6:18], out[18:30])) < 0.002
        assert all(abs(math.hypot(*out[6 + 3 * row:9 + 3 * row]) - 1) < 0.001 for row in range(3)) or bent
