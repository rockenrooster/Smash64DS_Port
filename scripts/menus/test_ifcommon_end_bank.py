"""Execute the actual end-message preparation and VRAM writes on the host."""
import re
import shutil
import subprocess
from pathlib import Path
from source_test_helpers import function, braced, source as read_split

ROOT = Path(__file__).resolve().parents[2]


def test_actual_end_bank_preserves_go_sparks_and_tags_and_retries(tmp_path):
    source = read_split(ROOT / 'src/nds/nds_ifcommon_oam.c')
    # A define may continue over backslashed lines (the Training bank's does).
    defines = '\n'.join(re.findall(r'^#define NDS_IFCOMMON_(?:ASSET_COUNT|MAX_TILES|OBJ_VRAM_BYTES|GAME_STATUS_SIZE|END_FIRST|\w+_BANK_\w+|ANNOUNCE_\w+|USED_BYTES|GO_REST_VBLANKS)\b(?:[^\n]*\\\n)*[^\n]*', source, re.M))
    # Keep full macro names: the noncapturing expression above returns lines.
    types = '\n'.join(re.search(r'typedef struct '+n+r'\b.*?\} '+n+r';', source, re.S)[0]
                      for n in ('NDSIFCommonTileSpec','NDSIFCommonAssetSpec','NDSIFCommonNativeTile','NDSIFCommonNativeAsset','NDSIFCommonEndSlot'))
    tables = '\n'.join(braced(source, p, True) for p in (
        r'enum NDSIFCommonNativeAssetKind\b', r'enum NDSIFCommonNativeFallbackReason\b',
        r'static const NDSIFCommonAssetSpec sNdsIFCommonAssetSpecs\[',
        r'static const NDSIFCommonEndSlot sNdsIFCommonTimeUpSlots\[',
        r'static const NDSIFCommonEndSlot sNdsIFCommonGameSetSlots\['))
    code = r'''
#include <assert.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
typedef uint32_t u32; typedef uint16_t u16; typedef uint8_t u8; typedef int32_t s32;
typedef int SpriteSize;
typedef struct { int unused; } Sprite;
typedef struct { int unused; } Bitmap;
#define TRUE 1
#define FALSE 0
#define NDS_RENDERER_HW_TRIANGLES 1
#define SpriteColorFormat_Bmp 3
#define TILE(sx,sy,sw,sh,cw,ch,px,py) {sx,sy,sw,sh,cw,ch,px,py}
#define NO_TILE TILE(0,0,0,0,0,0,0,0)
''' + defines + '\n' + types + '\n' + tables + r'''
static u16 vram[32768], preserved[32768];
#define SPRITE_GFX vram
static NDSIFCommonNativeAsset sNdsIFCommonAssets[NDS_IFCOMMON_ASSET_COUNT];
static const void *sNdsIFCommonPreparedFile;
static size_t sNdsIFCommonPreparedFileSize;
static u32 sNdsIFCommonPrepared,sNdsIFCommonAnnounceActive,sNdsIFCommonAnnounceGameSet;
static u32 gNdsIFCommonNativeOamPrepareTiles,gNdsIFCommonNativeOamPrepareAssets;
static u32 gNdsIFCommonNativeOamPrepareFailCount,gNdsIFCommonNativeOamLastFallbackReason;
static u32 gNdsIFCommonNativeOamPrepareTicks,gNdsIFCommonNativeOamPrepareSuccessCount;
static unsigned writes;
static Sprite sprite;
static u32 cpuGetTiming(void) { return 1; }
static SpriteSize ndsIFCommonSpriteSize(u32 w,u32 h) { assert(w&&h); return 1; }
static void dmaFillHalfWords(u16 value,void *dst,u32 bytes)
{ assert(value==0);assert((u16*)dst>=vram&&((u8*)dst+bytes)<=(u8*)(vram+32768)); memset(dst,0,bytes); ++writes; }
/* (The pixels themselves: test_ifcommon_bake.py.) */
typedef struct { int unused; } NDSIFCommonSource;
static s32 ndsIFCommonOpenSource(NDSIFCommonSource *o,const Sprite *s,const void *f,size_t n,u32 bits)
{ (void)o;(void)f;(void)n; return s!=NULL&&bits==32u; }
static void ndsIFCommonBakeGoRow(const NDSIFCommonSource *o,u32 x,u32 y,u32 count,u16 *out)
{ (void)o; for (; count!=0u; --count, ++x) *out++ = (u16)(0x8000u|((x+y)&0x7fff)); }
/* The classic path: the letters' pixels are resident (not the compact,
 * pre-baked bank images), and the common letters reset is a no-op here. */
static u32 sNdsIFCommonCompact;
static const u16 *sNdsIFCommonEndBaked[2];
static u32 sNdsIFCommonEndBakedWords[2];
static void ndsIFCommonResetCommonLetters(void) {}
/* The banks lent to the frame queue (nds_platform.c): what it was told, and
 * how many tiles had been written by then. */
static u32 sNdsIFCommonGoShownAt,sNdsIFCommonGoLent,sNdsIFCommonEndLent;
static u32 sNdsIFCommonPauseOwnsBank,sNdsIFCommonCommonLetterCount,vblank=1000;
static u32 shrinks,shrunk_to,written_before;
static u32 ndsPlatformVBlankCount(void) { return vblank; }
static void ndsPlatformQueueShrink(u32 words) { ++shrinks;shrunk_to=words;written_before=writes; }
#define NDS_DIAG(...) do { __VA_ARGS__; } while (0)
static u32 gNdsIFCommonEndBakedFailCount, gNdsIFCommonEndBakedDecodeCount;
''' + function(source,'ndsIFCommonBakeDirectAssetTo') + '\n' + function(source,'ndsIFCommonBakeDirectAsset') + '\n' + function(source,'ndsIFCommonEndAssetActive') + '\n' + '\n'.join(function(source, n) for n in (
        'ndsIFCommonEndBankIdle', 'ndsIFCommonNativeOamLendBanks', 'ndsIFCommonTakeEndBank',
        'ndsIFCommonNativeOamPrepareAnnouncement')) + r'''
int main(void) {
 unsigned i,before;
 u32 bytes=0;
 assert(!ndsIFCommonNativeOamPrepareAnnouncement(0));
 assert(!ndsIFCommonNativeOamPrepareAnnouncement(2));
 for(i=0;i<NDS_IFCOMMON_ASSET_COUNT;i++) {
   sNdsIFCommonAssets[i].sprite=&sprite;
   sNdsIFCommonAssets[i].width=sNdsIFCommonAssets[i].height=256;
   sNdsIFCommonAssets[i].tile_count=sNdsIFCommonAssetSpecs[i].tile_count;
 }
 sNdsIFCommonPrepared=1;sNdsIFCommonPreparedFile=&sprite;
 sNdsIFCommonPreparedFileSize=NDS_IFCOMMON_GAME_STATUS_SIZE;
 memset(vram,0x55,sizeof(vram));memcpy(preserved,vram,sizeof(vram));
 assert(ndsIFCommonNativeOamPrepareAnnouncement(0));
 assert(ndsIFCommonEndAssetActive(nNDSIFCommonAssetEndT));
 assert(!ndsIFCommonEndAssetActive(nNDSIFCommonAssetEndG));
 before=writes;assert(ndsIFCommonNativeOamPrepareAnnouncement(0));assert(writes==before);
 /* Failure after partial writes must leave the phase unavailable. */
 sNdsIFCommonAssets[nNDSIFCommonAssetEndM].sprite=NULL;
 assert(!ndsIFCommonNativeOamPrepareAnnouncement(1));
 assert(!sNdsIFCommonAnnounceActive && writes>before);
 assert(!ndsIFCommonEndAssetActive(nNDSIFCommonAssetEndT));
 sNdsIFCommonAssets[nNDSIFCommonAssetEndM].sprite=&sprite;
 assert(ndsIFCommonNativeOamPrepareAnnouncement(1));
 assert(ndsIFCommonEndAssetActive(nNDSIFCommonAssetEndG));
 assert(!ndsIFCommonEndAssetActive(nNDSIFCommonAssetEndP));
 before=writes;assert(ndsIFCommonNativeOamPrepareAnnouncement(1));assert(writes==before);
 assert(!memcmp(vram,preserved,NDS_IFCOMMON_GO_BANK_BYTES));
 assert(!memcmp((u8*)vram+NDS_IFCOMMON_SPARK_BANK_BASE,(u8*)preserved+NDS_IFCOMMON_SPARK_BANK_BASE,
                sizeof(vram)-NDS_IFCOMMON_SPARK_BANK_BASE));
 /* Nothing is lent before GO has been drawn, nor while its last frame may
  * still be waiting: the count it is kept by is odd, so it can be one ahead. */
 assert(shrinks==0 && ndsIFCommonNativeOamLendBanks(&bytes)==NULL);
 sNdsIFCommonAnnounceActive=0;
 sNdsIFCommonGoShownAt=vblank|1u;assert(ndsIFCommonNativeOamLendBanks(&bytes)==NULL);
 vblank+=NDS_IFCOMMON_GO_REST_VBLANKS;assert(ndsIFCommonNativeOamLendBanks(&bytes)==NULL);
 ++vblank;assert(ndsIFCommonNativeOamLendBanks(&bytes)==(u32*)vram);
 assert(bytes==NDS_IFCOMMON_GO_BANK_BYTES+NDS_IFCOMMON_END_BANK_BYTES && bytes==NDS_IFCOMMON_SPARK_BANK_BASE);
 assert(ndsIFCommonNativeOamLendBanks(&bytes)==NULL);       /* once a scene */
 /* TIME UP takes the end bank back before its first tile, and only once. */
 before=writes;assert(ndsIFCommonNativeOamPrepareAnnouncement(0));
 assert(shrinks==1 && written_before==before && writes>before);
 assert(shrunk_to*sizeof(u32)==NDS_IFCOMMON_GO_BANK_BYTES);
 assert(ndsIFCommonNativeOamPrepareAnnouncement(1) && shrinks==1);
 /* A pause display that lies there already keeps it. */
 sNdsIFCommonGoLent=0;sNdsIFCommonAnnounceActive=0;sNdsIFCommonPauseOwnsBank=1;
 assert(ndsIFCommonNativeOamLendBanks(&bytes)==(u32*)vram && bytes==NDS_IFCOMMON_GO_BANK_BYTES);
 assert(ndsIFCommonNativeOamPrepareAnnouncement(0) && shrinks==1);
 return 0;
}
'''
    cc = shutil.which('gcc') or shutil.which('clang')
    assert cc
    c, exe = tmp_path/'banks.c', tmp_path/'banks.exe'
    c.write_text(code)
    result = subprocess.run([cc,'-std=c11','-Wall','-Wextra','-Werror',str(c),'-o',str(exe)],capture_output=True,text=True)
    assert result.returncode == 0, result.stderr
    result = subprocess.run([str(exe)],capture_output=True,text=True)
    assert result.returncode == 0, result.stdout+result.stderr
