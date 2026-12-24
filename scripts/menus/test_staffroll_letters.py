"""The credits' letters are textures made once and kept, until a battle resets texture memory: then their names are dead,
or another texture's. A second staff roll of a session must make its letters again, and must delete none of the old names."""
import re
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / 'src/import/battleship_scstaffroll.c'

HARNESS = r'''
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef int32_t s32;
#define TRUE 1
#define FALSE 0
#define ARRAY_COUNT(a) (sizeof(a) / sizeof((a)[0]))
typedef struct { u32 offset, width, height; } Info;
static const Info dSCStaffrollNameAndJobSpriteInfo[4] = { { 0, 9, 12 }, { 64, 5, 12 }, { 128, 17, 12 }, { 192, 8, 12 } };
static u8 file[1024]; static void *sSCStaffrollFiles[1] = { file };         /* the same address in every staff roll */
#define lbRelocGetFileData(type, base, offset) ((type)((u8 *)(base) + (uintptr_t)(offset)))
volatile u32 gNdsRendererSceneTextureVramResetCount;
static u32 made, next_name, deleted;
static s32 ndsRendererHardwarePrepareIFCommonA3I5Atlas(u32 w, u32 h, const u16 *ramp, s32 (*fill)(u8 *, u32, void *), void *user, u32 *name)
{
    static u8 pixels[4096];
    if (*name != 0u) deleted++;                 /* the renderer gives a name back before it makes another */
    made++; *name = ++next_name;
    return (ramp[31] == 0x7fffu) && fill(pixels, w * h, user);
}
static void ndsRendererHardwareReleaseIFCommonCloudAtlas(u32 *name) { deleted++; *name = 0u; }
@CODE@
int main(void)
{
    u32 first[4], i;
    gNdsRendererSceneTextureVramResetCount = 6u;
    for (i = 0; i < 4; i++) first[i] = ndsStaffrollGlyphTexture(i);
    for (i = 0; i < 4; i++) if (ndsStaffrollGlyphTexture(i) != first[i]) return 1;     /* kept within a staff roll */
    if (made != 4u) return 2;
    gNdsRendererSceneTextureVramResetCount = 10u;                                       /* matches in between */
    for (i = 0; i < 4; i++) if (ndsStaffrollGlyphTexture(i) == first[i]) return 3;      /* a dead name */
    if ((made != 8u) || (deleted != 0u)) return 4;
    return 0;
}
'''


def test_letters_are_made_again_after_a_texture_reset(tmp_path):
    text = SOURCE.read_text(encoding='utf-8')
    code = text[text.index('static u32 sNdsStaffrollGlyphNames['):text.index('static void ndsStaffrollDrawGObjGlyphs(')]
    code = re.sub(r'^volatile u32 gNdsStaffrollGlyph\w+;$', '', code, flags=re.M)
    c = tmp_path / 'letters.c'
    c.write_text(HARNESS.replace('@CODE@', code), encoding='utf-8')
    exe = tmp_path / 'letters.exe'
    subprocess.run(['gcc', '-O1', '-std=gnu11', '-w', str(c), '-o', str(exe)], check=True)
    assert subprocess.run([str(exe)]).returncode == 0
