"""A fighter's materials are folded in one pass into what three passes made of them.

ndsFtrLeanFoldMaterials (renderer_fighter_lean.c) reads a drawn root's materials when a hand or a face has changed. It is
compiled from the source, beside ndsRendererAdapterMaterialIdentity and ndsFtrLeanBuildWatch, whose word and whose watch
list a later draw compares with its own, and runs over random chains. The two keys of a root must tell any two materials
apart, the second all but their pictures."""
import re
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
LEAN = ROOT / 'src/port/renderer_fighter_lean.c'
HASHES = ROOT / 'src/port/renderer_adapter_stage_packet.c'
HEAD = r'''
#include <float.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef int32_t s32; typedef float f32;
#define TRUE 1
#define FALSE 0
#define NDS_RENDERER_ADAPTER_NATIVE_MATERIAL_MAX 4u
#define NDS_FTR_LEAN_WATCH_MAX 6u
#define NDS_FTR_LEAN_WATCH_ALL 0xffu
#define NDS_FTR_LEAN_ROOT_MAX 24u
#define AOBJ_ANIM_NULL (-FLT_MAX)
/* Thirty words, the six colours from the twentieth on, as the source's. */
typedef struct { u32 first[20]; u32 primcolor, envcolor, blendcolor, light1color, light1ambient, light2color, last[4]; } MObjSub;
typedef struct MObj { struct MObj *next; u32 other[3]; MObjSub sub; u16 texture_id_curr, texture_id_next; f32 lfrac, palette_id;
    u32 more[2]; f32 anim_wait; } MObj;
typedef struct { MObj *mobj; } DObj;
typedef struct { u8 watch_count; const MObj *watch[NDS_FTR_LEAN_WATCH_MAX]; u32 watch_hash[NDS_FTR_LEAN_WATCH_MAX];
    DObj *material_dobjs[NDS_FTR_LEAN_ROOT_MAX]; } NDSFtrLeanInstance;
static u32 gNdsFtrLeanRootMaterialKey[NDS_FTR_LEAN_ROOT_MAX], gNdsFtrLeanRootGeometryKey[NDS_FTR_LEAN_ROOT_MAX];
'''
MAIN = r'''
static u32 state = 20261223u;
static u32 rnd(u32 n) { state = state * 1664525u + 1013904223u; return (u32)(((uint64_t)state * n) >> 32); }
int main(void)
{
    static MObj mobjs[NDS_FTR_LEAN_ROOT_MAX][6]; static DObj dobjs[NDS_FTR_LEAN_ROOT_MAX];
    u32 round, i, k, differ = 0u, blind = 0u, pictures = 0u, all = 0u, watched = 0u, longer = 0u;

    for (round = 0u; round < 20000u; round++) {
        NDSFtrLeanInstance a, b; u32 ident = 2166136261u, count = 1u + rnd(NDS_FTR_LEAN_ROOT_MAX), counts[NDS_FTR_LEAN_ROOT_MAX];
        memset(&a, 0, sizeof(a));
        for (i = 0u; i < count; i++) {
            const u32 n = rnd(5u);
            for (k = 0u; k < n; k++) {
                u32 *w = (u32 *)&mobjs[i][k].sub, j;
                for (j = 0u; j < 33u; j++) w[j] = rnd(4u) ? rnd(0xffffffffu) : 0u;
                mobjs[i][k].anim_wait = rnd(6u) ? AOBJ_ANIM_NULL : (f32)rnd(9u);
                mobjs[i][k].next = (k + 1u < n) ? &mobjs[i][k + 1u] : NULL;
            }
            dobjs[i].mobj = n ? mobjs[i] : NULL; counts[i] = n; a.material_dobjs[i] = rnd(9u) ? &dobjs[i] : NULL;
            if (a.material_dobjs[i] == NULL) counts[i] = 0u;
        }
        b = a;
        for (i = 0u; i < count; i++) differ += ndsFtrLeanFoldMaterials(&a, i, &ident) != counts[i];
        differ += ident != ndsRendererAdapterMaterialIdentity(a.material_dobjs, count);
        ndsFtrLeanBuildWatch(&b, count);
        differ += a.watch_count != b.watch_count;
        if (a.watch_count == NDS_FTR_LEAN_WATCH_ALL) all++;
        else { differ += memcmp(a.watch, b.watch, a.watch_count * sizeof(a.watch[0])) || memcmp(a.watch_hash, b.watch_hash, a.watch_count * 4u); watched += a.watch_count; }
        /* One word of one material moves: both keys tell, but the pictures' in the second only by the first. */
        i = rnd(count);
        if (counts[i] != 0u) {
            const u32 key = gNdsFtrLeanRootMaterialKey[i], geometry = gNdsFtrLeanRootGeometryKey[i], word = rnd(33u);
            const u32 picture = word == 30u || word == 32u;
            ((u32 *)&mobjs[i][rnd(counts[i])].sub)[word] ^= 1u << rnd(32u);
            a.watch_count = 0u; (void)ndsFtrLeanFoldMaterials(&a, i, &ident);
            blind += gNdsFtrLeanRootMaterialKey[i] == key;
            blind += (gNdsFtrLeanRootGeometryKey[i] == geometry) != picture;
            pictures += picture;
            /* A chain that does not end is not followed. */
            mobjs[i][counts[i] - 1u].next = mobjs[i]; a.watch_count = 0u;
            longer += ndsFtrLeanFoldMaterials(&a, i, &ident) == NDS_RENDERER_ADAPTER_NATIVE_MATERIAL_MAX + 1u;
        }
    }
    printf("%u %u %u %u %u %u\n", differ, blind, pictures, all, watched, longer);
    return 0;
}
'''


def function(source, name):
    at = re.search(rf'^static [^;{{]*?\b{name}\((?=[^;]*?\)\s*\{{)', source, re.M | re.S).start()
    return re.sub(r'__attribute__\(\((?:[^()]|\([^()]*\))*\)\)', '', source[at:source.index('\n}\n', at) + 3])


def test_one_pass_folds_as_three(tmp_path):
    lean, hashes = LEAN.read_text(encoding='utf-8'), HASHES.read_text(encoding='utf-8')
    c = tmp_path / 'fold.c'
    c.write_text('\n'.join([HEAD] + [function(hashes, name) for name in ('ndsRendererAdapterMaterialAnimHash', 'ndsRendererAdapterMaterialIdentity')] +
                           [function(lean, name) for name in ('ndsFtrLeanFoldMaterials', 'ndsFtrLeanBuildWatch')] + [MAIN]), encoding='utf-8')
    exe = tmp_path / 'fold.exe'
    subprocess.run(['gcc', '-O2', '-fno-strict-aliasing', '-w', str(c), '-o', str(exe)], check=True)
    out = subprocess.run([str(exe)], capture_output=True, text=True, check=True).stdout
    differ, blind, pictures, everything, watched, longer = map(int, out.split())
    assert differ == blind == 0
    assert min(pictures, everything, watched, longer) > 500
