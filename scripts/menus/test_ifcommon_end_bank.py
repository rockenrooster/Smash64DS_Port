"""Execute the actual end-message preparation and VRAM writes on the host. The
banks' pictures are the build's (test_game_status.py): here a pattern stands for
each, packed as the build packs one."""
import re
import shutil
import subprocess
import sys
from pathlib import Path
from source_test_helpers import function, braced, source as read_split

sys.path[:0] = [str(Path(__file__).resolve().parents[1])]
from generate_game_status import encode  # noqa: E402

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
    # Zeros, runs and lone zeros, and no two banks alike.
    streams = [encode(b''.join((0 if i // 50 % 3 == message else 0x8000 | (i * 7 + message) & 0x7fff).to_bytes(2, 'little')
                               for i in range(20736 // 2))) for message in range(2)]
    packed = ''.join(f'static const u16 packed{i}[] = {{{",".join(map(str, s))}}};\n' for i, s in enumerate(streams))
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
static Sprite sprite;
static u32 cpuGetTiming(void) { return 1; }
static SpriteSize ndsIFCommonSpriteSize(u32 w,u32 h) { assert(w&&h); return 1; }
static u16 *sNdsIFCommonEndBaked[2];
static u32 sNdsIFCommonEndBakedWords[2];
static void ndsIFCommonResetCommonLetters(void) {}
/* The banks lent to the frame queue (nds_platform.c): what it was told, and
 * what lay in the end bank then. */
static u32 sNdsIFCommonGoShownAt,sNdsIFCommonGoLent,sNdsIFCommonEndLent;
static u32 sNdsIFCommonPauseOwnsBank,sNdsIFCommonCommonLetterCount,vblank=1000;
static u32 shrinks,shrunk_to; static u16 bank_then[NDS_IFCOMMON_END_BANK_BYTES/2];
static u32 ndsPlatformVBlankCount(void) { return vblank; }
static void ndsPlatformQueueShrink(u32 words) { ++shrinks;shrunk_to=words;memcpy(bank_then,(u8*)vram+NDS_IFCOMMON_END_BANK_BASE,sizeof(bank_then)); }
#define NDS_DIAG(...) do { __VA_ARGS__; } while (0)
static u32 gNdsIFCommonEndBakedFailCount, gNdsIFCommonEndBakedDecodeCount;
''' + packed + r'''
/* The bank as a pattern gives it. */
static u32 shows(const u16 *bank, u32 message)
{
    u32 i;
    for (i=0;i<NDS_IFCOMMON_END_BANK_BYTES/2;i++)
        if (bank[i] != ((i/50%3==message) ? 0u : (0x8000u|((i*7+message)&0x7fffu)))) return 0;
    return 1;
}
#define END_BANK ((u16 *)((u8 *)vram + NDS_IFCOMMON_END_BANK_BASE))
''' + '\n'.join(function(source, n) for n in ('ndsIFCommonLayTiles', 'ndsIFCommonUnpack', 'ndsIFCommonEndAssetActive')) + '\n' + '\n'.join(function(source, n) for n in (
        'ndsIFCommonEndBankIdle', 'ndsIFCommonNativeOamLendBanks', 'ndsIFCommonTakeEndBank',
        'ndsIFCommonNativeOamPrepareAnnouncement')) + r'''
int main(void) {
 unsigned i;
 u32 bytes=0;
 assert(!ndsIFCommonNativeOamPrepareAnnouncement(0));
 assert(!ndsIFCommonNativeOamPrepareAnnouncement(2));
 for(i=0;i<NDS_IFCOMMON_ASSET_COUNT;i++) {
   sNdsIFCommonAssets[i].sprite=&sprite;
   sNdsIFCommonAssets[i].width=sNdsIFCommonAssets[i].height=256;
   sNdsIFCommonAssets[i].tile_count=sNdsIFCommonAssetSpecs[i].tile_count;
 }
 sNdsIFCommonPrepared=1;sNdsIFCommonPreparedFile=&sprite;
 sNdsIFCommonPreparedFileSize=21056;
 memset(vram,0x55,sizeof(vram));memcpy(preserved,vram,sizeof(vram));
 /* Not loaded: said, and the letters stay unavailable. */
 assert(!ndsIFCommonNativeOamPrepareAnnouncement(0) && !sNdsIFCommonAnnounceActive);
 assert(sNdsIFCommonAssets[nNDSIFCommonAssetEndT].tiles[0].gfx==NULL && !memcmp(vram,preserved,sizeof(vram)));
 sNdsIFCommonEndBaked[0]=(u16*)packed0;sNdsIFCommonEndBakedWords[0]=sizeof(packed0)/2;
 sNdsIFCommonEndBaked[1]=(u16*)packed1;sNdsIFCommonEndBakedWords[1]=sizeof(packed1)/2;
 assert(ndsIFCommonNativeOamPrepareAnnouncement(0) && shows(END_BANK,0));
 assert(ndsIFCommonEndAssetActive(nNDSIFCommonAssetEndT));
 assert(!ndsIFCommonEndAssetActive(nNDSIFCommonAssetEndG));
 assert(sNdsIFCommonAssets[nNDSIFCommonAssetEndI].tiles[0].gfx==(u16*)((u8*)END_BANK+3072));
 assert(sNdsIFCommonAssets[nNDSIFCommonAssetEndI].tiles[1].gfx==(u16*)((u8*)END_BANK+3072+16*32*2));
 /* Asked for again it is not written again. */
 END_BANK[7]^=1;assert(ndsIFCommonNativeOamPrepareAnnouncement(0) && !shows(END_BANK,0));
 /* A stream that is cut off, goes on too long or has an empty run leaves the phase
  * unavailable; a right one makes it good. */
 sNdsIFCommonEndBakedWords[1]--;
 assert(!ndsIFCommonNativeOamPrepareAnnouncement(1) && !sNdsIFCommonAnnounceActive);
 assert(!ndsIFCommonEndAssetActive(nNDSIFCommonAssetEndT) && sNdsIFCommonAssets[nNDSIFCommonAssetEndG].tiles[0].gfx==NULL);
 { static u16 bad[sizeof(packed1)/2+2]; memcpy(bad,packed1,sizeof(packed1)); bad[sizeof(packed1)/2]=3;
   sNdsIFCommonEndBaked[1]=bad;sNdsIFCommonEndBakedWords[1]=sizeof(packed1)/2+1; assert(!ndsIFCommonNativeOamPrepareAnnouncement(1));
   bad[0]=0;sNdsIFCommonEndBakedWords[1]=sizeof(packed1)/2; assert(!ndsIFCommonNativeOamPrepareAnnouncement(1));
   bad[0]=0xffff; assert(!ndsIFCommonNativeOamPrepareAnnouncement(1)); }
 sNdsIFCommonEndBaked[1]=(u16*)packed1;sNdsIFCommonEndBakedWords[1]=sizeof(packed1)/2;
 assert(ndsIFCommonNativeOamPrepareAnnouncement(1) && shows(END_BANK,1));
 assert(ndsIFCommonEndAssetActive(nNDSIFCommonAssetEndG));
 assert(!ndsIFCommonEndAssetActive(nNDSIFCommonAssetEndP));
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
 memset(END_BANK,0x33,NDS_IFCOMMON_END_BANK_BYTES);assert(ndsIFCommonNativeOamPrepareAnnouncement(0));
 assert(shrinks==1 && shows(END_BANK,0));
 for(i=0;i<NDS_IFCOMMON_END_BANK_BYTES/2;i++) assert(bank_then[i]==0x3333u);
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
