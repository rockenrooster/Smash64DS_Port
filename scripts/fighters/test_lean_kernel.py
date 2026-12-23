"""The fighter joint kernel (src/nds/nds_ftr_lean_kernel.c) against exact math.

Compiles the kernel itself for the host, its ARM multiplies in their C form, and
composes random skeletons with it: chains of twelve joints with the angles,
offsets and scales fighters use, a joint without a transform and one that takes
the source builder's cells among them. Every site must be the matrix the source's
formulas give in double precision, to a few units of what a site can hold."""
import math
import random
import re
import struct
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
KERNEL = ROOT / 'src/nds/nds_ftr_lean_kernel.c'
HEADER = ROOT / 'include/nds/renderer_fighter_lean.h'
FIXED = ROOT / 'include/nds/nds_arm_fixed.h'
SINE_SOURCE = ROOT / 'decomp/BattleShip-main/decomp/src/sys/sintable.c'
# The game's own table, not a computed one: its half period runs over 2,047
# steps, which is the symmetry the kernel's half table stands on.
SINE = [int(v, 16) for v in re.findall(r'0x[0-9A-Fa-f]{4}\b', SINE_SOURCE.read_text(encoding='utf-8'))]
assert len(SINE) == 0x800

STUB = r'''
#include <stdint.h>
#include <stddef.h>
typedef uint8_t u8; typedef uint16_t u16; typedef int16_t s16; typedef uint32_t u32; typedef int32_t s32;
typedef int64_t s64; typedef uint64_t u64; typedef float f32;
#define TRUE 1
#define FALSE 0
typedef struct { union { struct { f32 x, y, z; } f; } vec; } Vec;
typedef struct DObj { struct DObj *parent; Vec translate, rotate, scale; } DObj;
typedef struct { s32 m[4][4]; } NDSRendererMatrix20p12;
static s64 ndsHwMathDivideFast(s64 numerator, s64 denominator) { return numerator / denominator; }
'''
MAIN = r'''
#include <stdio.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif
#define N 12
static s32 sCells[12];
static s32 slow(DObj *d, s32 *accum, s32 *cells, u32 *has_local)
{ (void)d; (void)accum; for (int i = 0; i < 12; i++) cells[i] = sCells[i]; *has_local = 1; return 1; }
int main(void)
{
    static DObj d[N]; static NDSFtrLeanJoint j[N]; static u32 site[N][12]; u32 *sites[N];
    static NDSRendererMatrix20p12 worlds[N]; u32 mask; s32 sx, sy; u32 kinds[N];
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY); _setmode(_fileno(stdout), _O_BINARY);
#endif
    while (fread(&mask, 4, 1, stdin) == 1) {
        fread(&sx, 4, 1, stdin); fread(&sy, 4, 1, stdin); fread(sCells, 4, 12, stdin); fread(kinds, 4, N, stdin);
        for (int i = 0; i < N; i++) {
            fread(&d[i].translate, 4, 9, stdin);
            d[i].parent = i ? &d[i - 1] : (DObj *)1;
            j[i].dobj = &d[i]; j[i].parent = d[i].parent; j[i].depth = i; j[i].binding = i; j[i].local_kind = kinds[i];
            sites[i] = site[i];
        }
        if (!ndsFtrLeanKernelCompose(j, N, sites, worlds, mask, sx, sy, 0, slow)) return 2;
        fwrite(site, 4, N * 12, stdout); fwrite(worlds, 4, N * 16, stdout);
        d[5].parent = &d[2];
        if (ndsFtrLeanKernelCompose(j, N, sites, worlds, mask, sx, sy, 0, slow)) return 3;
    }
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
    source = FIXED.read_text(encoding='utf-8') + KERNEL.read_text(encoding='utf-8')
    source = re.sub(r'^#include <.*>$', '', source, flags=re.M).replace('extern u16 gSYSinTable[0x800];', '')
    c = tmp_path / 'kernel.c'
    table = f'u16 gSYSinTable[0x800] = {{{",".join(map(str, SINE))}}};'
    c.write_text('\n'.join([STUB, table, *parts, source, MAIN]), encoding='utf-8')
    exe = tmp_path / 'kernel.exe'
    subprocess.run(['gcc', '-O2', '-fwrapv', '-fno-strict-aliasing', '-w', str(c), '-o', str(exe)], check=True)
    return exe


def mul(a, b):
    return [[sum(a[r][k] * b[k][c] for k in range(4)) for c in range(4)] for r in range(4)]


def sine(index):
    value = SINE[index & 0x7ff] / 32768
    return -value if index & 0x800 else value


def trs(t, r, s):
    """sys/matrix.c syMatrixTraRotRpyRSca in double precision: its angles cut to
    4096 steps a turn and its sines from the table, so that what is left over is
    the kernel's own error and not the game's."""
    steps = [int(struct.unpack('<f', struct.pack('<f', a))[0] * 4096 / (2 * math.pi)) for a in r]
    (sr, sp, sy), (cr, cp, cy) = [sine(i) for i in steps], [sine(i + 0x400) for i in steps]
    m = [[cp * cy, cp * sy, -sp],
         [sr * sp * cy - cr * sy, sr * sp * sy + cr * cy, sr * cp],
         [cr * sp * cy + sr * sy, cr * sp * sy - sr * cy, cr * cp]]
    return [[v * s[i] for v in m[i]] + [0.0] for i in range(3)] + [list(t) + [1.0]]


def test_kernel_matches_exact_worlds(tmp_path):
    exe = build(tmp_path)
    rng = random.Random(20261221)
    cases, blob = [], b''
    for n in range(1000):
        shift_flag, scale_out = [(0, 1.0), (0x40000000, 4.0), (0x20000000, 2.0)][n % 3]
        shake = (rng.randint(-40000, 40000), rng.randint(-40000, 40000)) if n % 4 == 0 else (0, 0)
        kinds = [1] * 12
        if n % 5 == 0:
            kinds[rng.randint(1, 11)] = 0            # no local
        if n % 7 == 0:
            kinds[rng.randint(1, 11)] = 2            # the source builder's cells
        joints = []
        for i in range(12):
            t = [rng.uniform(-9000, 9000) for _ in range(3)] if i == 0 else [rng.uniform(-150, 150) for _ in range(3)]
            r = [rng.choice([0.0, rng.uniform(-7, 7), rng.uniform(-math.pi, math.pi), math.pi / 2]) for _ in range(3)]
            s = [1.0] * 3 if rng.random() < 0.8 else [rng.uniform(0.3, 1.5) for _ in range(3)]
            joints.append((t, r, s))
        ct, cr, cs = [30.0, -12.5, 4.0], [0.3, -1.1, 2.0], [1.1, 0.9, 1.0]
        cell = trs(ct, cr, cs)
        cells = [int(round(cell[a][b] * 65536)) for a in range(4) for b in range(3)]
        cases.append((shift_flag, scale_out, shake, kinds, joints, cell))
        blob += struct.pack('<I2i12i12I', shift_flag | 0xfff, *shake, *cells, *kinds)
        for t, r, s in joints:
            blob += struct.pack('<9f', *t, *r, *s)
    out = subprocess.run([str(exe)], input=blob, capture_output=True, check=True).stdout
    size = 12 * 12 * 4 + 12 * 16 * 4
    assert len(out) == size * len(cases)
    worst_basis = worst_shift = worst_world = 0.0
    for n, (_, scale_out, shake, kinds, joints, cell) in enumerate(cases):
        got = struct.unpack_from(f'<{12 * 12 + 12 * 16}i', out, n * size)
        world = [[float(a == b) for b in range(4)] for a in range(4)]
        reach = 1.0
        for i, (t, r, s) in enumerate(joints):
            if kinds[i] == 1:
                world = mul(trs(t, r, s), world)
                reach *= max(1.0, *s)
            elif kinds[i] == 2:
                world = mul(cell, world)
                reach *= 1.1
            site, full = got[i * 12:i * 12 + 12], got[144 + i * 16:144 + i * 16 + 16]
            for a in range(3):
                for b in range(3):
                    worst_basis = max(worst_basis, abs(site[a * 3 + b] / 4096 - world[a][b]) / reach)
                    assert full[a * 4 + b] == site[a * 3 + b]
                want = world[3][a] + (shake[a] / 4096 if a < 2 else 0.0)
                worst_shift = max(worst_shift, abs(site[9 + a] / 16 / scale_out - want) / reach)
                worst_world = max(worst_world, abs(full[12 + a] / 4096 - want) / reach)
            assert [full[3], full[7], full[11], full[15]] == [0, 0, 0, 4096]
    print(f'worst basis {worst_basis:.5f}, site translation {worst_shift:.3f}, world translation {worst_world:.3f}')
    # These chains are harsher than a fighter: joints 150 units apart on every
    # axis, a fifth of them scaled. Measured 2026-12-21: 0.0010, 0.29, 0.30; the
    # same kernel without its rounding gives 0.0024 and fails the first.
    assert worst_basis < 8 / 4096
    assert worst_shift < 0.75
    assert worst_world < 0.75
