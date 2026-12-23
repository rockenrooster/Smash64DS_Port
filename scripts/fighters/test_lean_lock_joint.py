"""A joint under an animation lock: the kernel's one loop against the long way.

ndsFtrLeanLockJoint (src/nds/nds_ftr_lean_kernel.c) stands in for
ndsFtrLeanLockLocal (src/port/renderer_fighter_lean.c), the source's lock formula,
with ndsFtrLeanRareJoint behind it, which puts its cells to the parent. All three
are compiled for the host out of the sources themselves and given the same random
joints: the values fighters have, Q12 poses and floats between them, scales of one
and others, and what no fighter should have. A joint the loop takes must come out the
same in every word: the site, the world its children stand on and the scale they
inherit. One it leaves goes the long way, so nothing may have been written."""
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/menus'))
sys.path.insert(0, str(Path(__file__).resolve().parent))
from source_test_helpers import function  # noqa: E402
from test_lean_kernel import FIXED, HEADER, KERNEL, SINE  # noqa: E402

LEAN = ROOT / 'src/port/renderer_fighter_lean.c'
MATH = ROOT / 'src/port/renderer_adapter_matrix_math.c'
INDEX = ROOT / 'include/nds/nds_fighter_matrix_index.h'
COLLISION = ROOT / 'include/nds/nds_collision_mtx.h'

STUB = r'''
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
typedef uint8_t u8; typedef uint16_t u16; typedef int16_t s16; typedef uint32_t u32; typedef int32_t s32;
typedef int64_t s64; typedef uint64_t u64; typedef float f32;
#define TRUE 1
#define FALSE 0
typedef struct { union { struct { f32 x, y, z; } f; } vec; } Vec;
typedef struct { u8 kind; } XObj;
typedef struct DObj { struct DObj *parent; void *parent_gobj; Vec translate, rotate, scale; u8 xobjs_num; XObj *xobjs[5]; } DObj;
typedef struct { s32 m[4][4]; } NDSRendererMatrix20p12;
#define DOBJ_PARENT_NULL ((DObj *)1)
#define nGCMatrixKindNull 0
#define NDS_RENDERER_ADAPTER_FIGHTER_PARTS_MTX_KIND 0x4b
#define ftGetParts(dobj) ((dobj)->parent_gobj)
static u32 gNdsFtrLeanLockFail;
static s64 ndsHwMathDivideFast(s64 numerator, s64 denominator) { return numerator / denominator; }
'''
MAIN = r'''
static u32 sSeed = 20261223u;
static u32 any(void) { sSeed ^= sSeed << 13; sSeed ^= sSeed >> 17; sSeed ^= sSeed << 5; return sSeed; }
static u32 below(u32 n) { return any() % n; }
static f32 between(f32 low, f32 high) { return low + (high - low) * ((f32)(any() >> 8) / 16777216.0f); }
static f32 bits(u32 u) { f32 f; memcpy(&f, &u, 4); return f; }
/* Q12 as the pose writes it, or any float, and now and then any bits at all. */
static f32 value(f32 reach, u32 odd)
{
    switch (below(8)) {
    case 0: return 0.0f;
    case 1: case 2: case 3: return (f32)(s32)(between(-reach, reach) * 4096.0f) / 4096.0f;
    case 4: if (odd) return bits(any());
    default: return between(-reach, reach);
    }
}
int main(void)
{
    static u32 taken, left, differ, wrote, refused, single, scaled;
    static XObj part = { NDS_RENDERER_ADAPTER_FIGHTER_PARTS_MTX_KIND };

    ndsFtrLeanSinHalfFill();
    for (u32 n = 0; n < 1000000u; n++) {
        const u32 odd = (n % 5u) == 0u;
        DObj d; NDSFtrLeanJoint joint; NDSFtrLeanWorld parent, a, b;
        s32 accum_a[2][3], accum_b[2][3]; u32 site_a[12], site_b[12]; const u32 shift = 6u + below(3);
        u32 a_ok, b_ok;

        memset(&d, 0, sizeof(d)); memset(&joint, 0, sizeof(joint));
        d.parent_gobj = &d; d.xobjs_num = 1; d.xobjs[0] = &part;
        joint.dobj = &d; joint.local_kind = NDS_FTR_LEAN_LOCAL_PARTS;
        for (int i = 0; i < 3; i++) (&d.translate.vec.f.x)[i] = value(below(4) ? 200.0f : 9000.0f, odd);
        for (int i = 0; i < 3; i++) (&d.rotate.vec.f.x)[i] = value(below(4) ? 6.4f : 60.0f, odd);
        /* The largest turn whose product is a tie of the rounding. */
        if (odd && !below(100)) (&d.rotate.vec.f.x)[below(3)] = below(2) ? 12288.0f : -12288.0f;
        for (int i = 0; i < 3; i++) {
            f32 *scale = &(&d.scale.vec.f.x)[i];
            *scale = below(3) ? 1.0f : value(below(4) ? 2.0f : 20.0f, odd);
            if ((*scale < 0.0f) && below(16)) *scale = -*scale;
        }
        for (int i = 0; i < 3; i++) {
            accum_a[0][i] = below(2) ? 0x10000 : (s32)(between(0.02f, 3.0f) * 65536.0f);
            if (odd && !below(6)) accum_a[0][i] = below(2) ? 0 : (s32)any();
        }
        if (odd && !below(20)) accum_a[0][0] = accum_a[0][1] = accum_a[0][2] = 0;
        parent.b0 = NDS_FTR_LEAN_PACK((s32)below(16384) - 8192, (s32)below(16384) - 8192);
        parent.b1 = NDS_FTR_LEAN_PACK((s32)below(16384) - 8192, (s32)below(16384) - 8192);
        parent.b2 = NDS_FTR_LEAN_PACK((s32)below(16384) - 8192, (s32)below(16384) - 8192);
        parent.z01 = NDS_FTR_LEAN_PACK((s32)below(16384) - 8192, (s32)below(16384) - 8192);
        parent.z2 = (s32)below(16384) - 8192;
        for (int i = 0; i < 3; i++) parent.t[i] = (s32)any() >> 6;
        memset(&a, 0x55, sizeof(a)); memset(&b, 0x55, sizeof(b));
        memset(site_a, 0x66, sizeof(site_a)); memset(site_b, 0x66, sizeof(site_b));
        memset(accum_a[1], 0x77, 12); memcpy(accum_b, accum_a, sizeof(accum_a));

        b_ok = (u32)ndsFtrLeanLockJoint(&d, &parent, &b, accum_b[0], accum_b[1], site_b, shift);
        gNdsFtrLeanLockFail = 0u;
        a_ok = (u32)longWay(&joint, &parent, &a, accum_a, site_a, shift, ndsFtrLeanLockLocal);
        if (b_ok != FALSE) {
            taken++;
            single += (d.scale.vec.f.x == 1.0f) && (d.scale.vec.f.y == 1.0f) && (d.scale.vec.f.z == 1.0f);
            scaled += (accum_a[0][0] != 0x10000);
            if ((a_ok == FALSE) || memcmp(&a, &b, sizeof(a)) || memcmp(site_a, site_b, sizeof(site_a)) ||
                memcmp(accum_a, accum_b, sizeof(accum_a))) {
                if (differ++ < 4u)
                    printf("differs: turn %.9g %.9g %.9g size %.9g %.9g %.9g accum %d %d %d ok %u\n", d.rotate.vec.f.x,
                           d.rotate.vec.f.y, d.rotate.vec.f.z, d.scale.vec.f.x, d.scale.vec.f.y, d.scale.vec.f.z,
                           accum_a[0][0], accum_a[0][1], accum_a[0][2], a_ok);
            }
        } else {
            static u8 same[64]; left++; refused += (a_ok == FALSE);
            memset(same, 0x55, sizeof(same)); wrote += memcmp(&b, same, sizeof(b)) != 0;
            memset(same, 0x66, sizeof(same)); wrote += memcmp(site_b, same, sizeof(site_b)) != 0;
            memset(same, 0x77, sizeof(same)); wrote += memcmp(accum_b[1], same, 12) != 0;
        }
    }
    printf("%u %u %u %u %u %u %u\n", taken, left, refused, single, scaled, differ, wrote);
    return 0;
}
'''


def build(tmp_path):
    header = HEADER.read_text(encoding='utf-8')

    def between(a, b):
        i = header.index(a)
        return header[i:header.index(b, i)]
    parts = [between('#define NDS_FTR_LEAN_LOCAL_NONE', '/* Slow local builder'),
             between('#define NDS_FTR_LEAN_ACCUM_ONE', '/* Composes `joint_count` joints.')]
    parts += re.findall(r'^#define NDS_FTR_LEAN_SITES_\w+ 0x\w+u.*$', header, re.M)
    kernel = KERNEL.read_text(encoding='utf-8')
    lean, matrix = LEAN.read_text(encoding='utf-8'), MATH.read_text(encoding='utf-8')
    collision = COLLISION.read_text(encoding='utf-8')
    rare = function(kernel, 'ndsFtrLeanRareJoint')
    long_way = '\n'.join([
        '#define ndsFtrLeanLockJoint(...) FALSE', rare.replace('ndsFtrLeanRareJoint', 'longWay'),
        '#undef ndsFtrLeanLockJoint'])
    assert 'ndsFtrLeanLockJoint' in rare, 'the loop is asked first'
    lock = '\n'.join([
        '#define NDS_COLLISION_F32_OVERFLOW INT32_MIN', function(collision, 'ndsCollisionF32ToFixed'),
        INDEX.read_text(encoding='utf-8'), function(matrix, 'ndsRendererAdapterFighterSinFromIndex'),
        function(matrix, 'ndsRendererAdapterFighterCosFromIndex'), function(lean, 'ndsFtrLeanLockLocal')])
    source = '\n'.join([FIXED.read_text(encoding='utf-8'), kernel, long_way, lock])
    source = re.sub(r'^#include <.*>$', '', source, flags=re.M).replace('extern u16 gSYSinTable[0x800];', '')
    source = re.sub(r', optimize\("Os"\)|, target\("arm"\)', '', source)
    table = f'u16 gSYSinTable[0x800] = {{{",".join(map(str, SINE))}}};'
    c = tmp_path / 'lock.c'
    c.write_text('\n'.join([STUB, table, *parts, source, MAIN]), encoding='utf-8')
    exe = tmp_path / 'lock.exe'
    subprocess.run(['gcc', '-O2', '-fwrapv', '-fno-strict-aliasing', '-w', str(c), '-o', str(exe)], check=True)
    return exe


def test_the_loop_is_the_long_way(tmp_path):
    out = subprocess.run([str(build(tmp_path))], capture_output=True, text=True, check=True).stdout
    print(out)
    taken, left, refused, single, scaled, differ, wrote = map(int, out.split('\n')[-2].split())
    assert differ == 0, out
    assert wrote == 0
    assert taken + left == 1000000
    # Each kind came up often enough to mean something.
    assert taken > 700000 and single > 200000 and scaled > 200000 and refused > 10000
