"""At a battle's end banks C and D go back to the background while the particle atlas stays for Results. The sheets in those
banks must leave the look-up and give up their names, and so must one whose second half has not come; those in A and B must stay."""
import re
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
PARTICLES = ROOT / 'src/nds/nds_renderer_particles.c'
EXIT = ROOT / 'src/nds/nds_renderer_fighter_vram.c'

HARNESS = r'''
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint32_t u32; typedef int32_t s32;
#define TRUE 1
#define FALSE 0
#define NDS_RENDERER_COLD
#define VRAM_A 0x06800000u
#define NDS_PARTICLE_QUAD_BASE_SHEETS 9u
#define NDS_PARTICLE_QUAD_ATLAS_SHEETS 20u
#define NDS_PARTICLE_SHEETS 24u
typedef struct { u32 texture_name, texture_format, palette_format; s32 palette_name; u32 valid; } Binding;
static Binding sNdsRendererParticleAtlasBinding[NDS_PARTICLE_SHEETS];
static int sNdsRendererParticleAtlasName[NDS_PARTICLE_SHEETS];
static u32 gNdsParticleQuadResidentSheets, sNdsParticleMaterialGen, sNdsRendererHardwareBoundTextureName;
static u32 sNdsParticleAnimNextSheet, sNdsParticleAnimHalf, deleted[64], stops;
static void ndsRendererHardwareFencedGlDeleteTextures(int n, int *name) { (void)n; deleted[*name]++; *name = 0; }
static void ndsRendererParticleAnimationStop(void) { stops++; sNdsParticleAnimNextSheet = 0; sNdsParticleAnimHalf = FALSE; }
@CODE@
static void place(u32 sheet, u32 lcd)
{
    sNdsRendererParticleAtlasName[sheet] = 10 + (int)sheet;
    sNdsRendererParticleAtlasBinding[sheet] = (Binding){ 10u + sheet, 0x2c000000u | ((lcd - VRAM_A) >> 3), 1u, 1, TRUE };
}
int main(void)
{
    u32 sheet;
    for (sheet = 0; sheet < 16; sheet++) place(sheet, 0x06808000u + (sheet * 0x2000u));     /* A and B */
    place(16, 0x0685a800u); place(17, 0x06840000u);                                         /* C, and its first byte */
    place(18, 0x06866720u); place(19, 0x06830000u);                                         /* D; B */
    place(20, 0x06860000u); place(21, 0x0683e000u);                                         /* Remix's own: D's first byte; B's end */
    gNdsParticleQuadResidentSheets = 0x7ffffu; sNdsParticleAnimNextSheet = 19; sNdsParticleAnimHalf = TRUE;  /* 19: its first half only */
    sNdsRendererHardwareBoundTextureName = 26; sNdsParticleMaterialGen = 5;
    ndsRendererParticleSheetsReleaseRange(0x06840000u, 0x06860000u);
    if ((gNdsParticleQuadResidentSheets != 0x4ffffu) || (stops != 1) || (sNdsParticleAnimHalf != FALSE)) return 1;
    if (sNdsRendererParticleAtlasName[16] || sNdsRendererParticleAtlasName[17] || sNdsRendererParticleAtlasName[19]) return 2;
    if (!sNdsRendererParticleAtlasName[18] || !sNdsRendererParticleAtlasName[20] || (sNdsParticleMaterialGen == 5)) return 3;
    if (sNdsRendererHardwareBoundTextureName != 0) return 4;
    ndsRendererParticleSheetsReleaseRange(0x06860000u, 0x06880000u);
    if (gNdsParticleQuadResidentSheets != 0xffffu) return 5;
    for (sheet = 0; sheet < 24; sheet++)
    {
        const u32 gone = ((sheet >= 16) && (sheet <= 20)) ? 1u : 0u;
        if (deleted[10 + sheet] != gone) return 6;
        if (gone && (sNdsRendererParticleAtlasBinding[sheet].valid != FALSE)) return 7;
    }
    return 0;
}
'''


def function(text, name):
    found = re.search(r'^[\w ]*\b' + name + r'\([^;{]*\)\n\{\n.*?^\}\n', text, re.S | re.M)
    assert found, name
    return found.group(0)


def test_sheets_of_returned_banks_leave_the_look_up(tmp_path):
    text = PARTICLES.read_text(encoding='utf-8')
    code = '\n'.join(function(text, n) for n in ('ndsRendererParticleSheetForget', 'ndsRendererParticleSheetsReleaseRange'))
    c = tmp_path / 'sheets.c'
    c.write_text(HARNESS.replace('@CODE@', code), encoding='utf-8')
    exe = tmp_path / 'sheets.exe'
    subprocess.run(['gcc', '-O1', '-std=gnu11', '-w', str(c), '-o', str(exe)], check=True)
    assert subprocess.run([str(exe)]).returncode == 0


def test_the_battles_end_asks_for_both_banks():
    text = EXIT.read_text(encoding='utf-8')
    for name, bank in (('ndsFtrAdmitExitBankC', 'C'), ('ndsFtrLeanAdmitBattleExit', 'D')):
        body = function(text, name)
        at = body.index('ndsRendererParticleSheetsReleaseRange(')
        assert f'NDS_FTR_ADMIT_{bank}_LO' in body[at:at + 120]
        # The bank is locked by then: nobody gets the places while the last picture still draws from them.
        assert body.index('glLockVRAMBank(') < at < body.index(f'ndsPlatformVramReturnBank{bank}(')
