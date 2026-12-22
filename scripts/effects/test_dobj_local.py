"""include/nds/nds_dobj_local.h against the game's own matrix code.

Both are compiled for the host: the source's syMatrixTra, syMatrixRotRpyR and
syMatrixTraRotRpyR, the port's syMatrixTraRotRpyRSca, and the conversion out of
the N64's half matrices, against ndsDObjLocalBuild. Every bit of every cell must
be the same, over random transforms and the values a float conversion trips on."""
import math
import random
import re
import struct
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / 'decomp/BattleShip-main/decomp/src/sys/matrix.c'
PORT = ROOT / 'src/import/battleship_sys_matrix.c'
DRAW = ROOT / 'src/nds/nds_renderer_dl_core.c'
LOCAL = ROOT / 'include/nds/nds_dobj_local.h'
FIXED = ROOT / 'include/nds/nds_collision_fixed.h'
SINE = re.findall(r'0x[0-9A-Fa-f]{4}\b', (ROOT / 'decomp/BattleShip-main/decomp/src/sys/sintable.c').read_text(encoding='utf-8'))
MACROS = (ROOT / 'decomp/BattleShip-main/decomp/include/macros.h').read_text(encoding='utf-8')
SINCOS = (ROOT / 'decomp/BattleShip-main/decomp/src/lb/lbdef.h').read_text(encoding='utf-8')

STUB = r'''
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif
typedef uint8_t u8; typedef uint16_t u16; typedef int16_t s16; typedef uint32_t u32; typedef int32_t s32;
typedef int64_t s64; typedef uint64_t u64; typedef float f32;
#define TRUE 1
#define FALSE 0
#define target(x) noinline
typedef struct { s32 m[4][4]; } Mtx;
typedef struct { s32 m[4][4]; } NDSRendererMatrix20p12;
#define NDS_RENDERER_N64_MTX_FRAC_BITS 16
#define NDS_RENDERER_DS_MTX_FRAC_BITS 12
#define NDS_FIGHTER_PACKET_EVICT(x)
'''
MAIN = r'''
int main(void)
{
    static f32 in[9]; u32 kind; static const u32 parts[5] = { 1u, 2u, 3u, 7u, 6u };
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
#endif
    unsigned long count = 0, bad = 0;
    while (fread(in, 4, 9, stdin) == 9) {
        for (kind = 0u; kind < 5u; kind++) {
            Mtx n64; NDSRendererMatrix20p12 was, is; const f32 *t = in, *r = in + 3, *s = in + 6;
            if (kind == 0u) syMatrixTra(&n64, t[0], t[1], t[2]);
            else if (kind == 1u) syMatrixRotRpyR(&n64, r[0], r[1], r[2]);
            else if (kind == 2u) syMatrixTraRotRpyR(&n64, t[0], t[1], t[2], r[0], r[1], r[2]);
            else if (kind == 3u) syMatrixTraRotRpyRSca(&n64, t[0], t[1], t[2], r[0], r[1], r[2], s[0], s[1], s[2]);
            /* lbCommonRotScaFuncMatrix, matrix kind 0x45 */
            else syMatrixTraRotRpyRSca(&n64, 0.0F, 0.0F, 0.0F, r[0], r[1], r[2], s[0], s[1], s[2]);
            ndsRendererMtxLoadN64ToDS20p12(&n64, &was);
            memset(&is, 0x55, sizeof(is));
            ndsDObjLocalBuild(t, r, s, parts[kind], is.m);
            count++;
            if (memcmp(&was, &is, sizeof(is)) != 0 && bad++ < 4u) {
                printf("kind %u t %.9g %.9g %.9g r %.9g %.9g %.9g s %.9g %.9g %.9g\n", kind, t[0], t[1], t[2], r[0], r[1], r[2], s[0], s[1], s[2]);
                for (int i = 0; i < 16; i++) printf("%d/%d ", was.m[i / 4][i % 4], is.m[i / 4][i % 4]);
                printf("\n");
            }
        }
    }
    printf("%lu matrices, %lu differ\n", count, bad);
    return bad != 0;
}
'''


def function(text, name):
    """`name`'s definition, the lines of its attributes and return type with it."""
    m = re.search(rf'^(?:[^\n;{{}}#/*]+\n){{0,3}}[^\n;{{}}#/*]*\b{name}\([^;{{]*\)\s*\{{', text, re.M)
    depth = 0
    for j in range(m.end() - 1, len(text)):
        depth += (text[j] == '{') - (text[j] == '}')
        if depth == 0:
            return text[m.start():j + 1]


def test_local_is_the_source_matrix(tmp_path):
    source, port, draw = (p.read_text(encoding='utf-8') for p in (SOURCE, PORT, DRAW))
    sincos = re.search(r'#define syGetSinCosUShort.*?\n\}\s*?\n', SINCOS, re.S).group(0)
    combine = '\n'.join(re.findall(r'#define COMBINE_(?:INTEGRAL|FRACTIONAL)[^\n]*', MACROS))
    header = FIXED.read_text(encoding='utf-8')
    fixed = '\n'.join([re.search(r'#define NDS_CFX_RAD_TO_ID[^\n]*(?:\\\n[^\n]*)*', header).group(0),
                       function(header, 'ndsCfxAngleIndexBits'), function(header, 'ndsCfxAngleIndex')])
    local = re.sub(r'^#include .*$', '', LOCAL.read_text(encoding='utf-8'), flags=re.M)
    overrides = port[port.index('#undef FTOFIX32'):port.index('#define syMatrixTraRotRpyRSca')]
    c = tmp_path / 'local.c'
    c.write_text('\n'.join([
        STUB, f'u16 gSYSinTable[0x800] = {{{",".join(SINE)}}};', fixed, combine, sincos,
        function(port, 'ndsMatrixFloatToFix'), overrides,
        *(function(source, n) for n in ('syMatrixTra', 'syMatrixRotRpyR', 'syMatrixTraRotRpyR')),
        function(port, 'syMatrixTraRotRpyRSca'),
        *(function(draw, n) for n in ('ndsRendererRoundShiftS32', 'ndsRendererMtxCellS16p16', 'ndsRendererMtxLoadN64ToDS20p12')),
        local, MAIN]), encoding='utf-8')
    exe = tmp_path / 'local.exe'
    subprocess.run(['gcc', '-O2', '-fwrapv', '-fno-strict-aliasing', '-w', str(c), '-o', str(exe)], check=True)
    rng = random.Random(20261221)
    odd_t = [0.0, -0.0, 1e-7, -1e-7, 0.5 / 65536, 1.0 / 32, -1.0 / 32, 32767.99, -32768.0, 40000.0, -1e9, 1e30, math.inf, 3e-41]
    odd_r = [0.0, -0.0, math.pi, -math.pi, math.pi / 2, -math.pi / 2, 2 * math.pi, 1e-6, 1e-40, 100.0, -1000.0, 0.7853982]
    odd_s = [0.0, 1.0, -1.0, 0.001, 0.00390625, 1.093, 8.0, 40.0, -20.0]

    def pick(odd, spread):
        return rng.choice(odd) if rng.random() < 0.2 else rng.uniform(-spread, spread)

    data = b''.join(struct.pack('<9f', *(pick(odd_t, rng.choice((20.0, 900.0, 12000.0))) for _ in range(3)),
                                *(pick(odd_r, 7.0) for _ in range(3)), *(pick(odd_s, 3.0) for _ in range(3)))
                    for _ in range(100000))
    run = subprocess.run([str(exe)], input=data, capture_output=True)
    print(run.stdout.decode())
    assert run.returncode == 0, run.stdout.decode()
    assert b'500000 matrices, 0 differ' in run.stdout
