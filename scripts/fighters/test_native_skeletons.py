"""Source-derived electric bodies and the actual native program selector."""
from pathlib import Path
import re
import shutil
import subprocess
import sys

import native_skeletons as skeletons

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts/menus"))
from test_menu_repair import function
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "scripts/menus"))
from source_test_helpers import source as read_split  # noqa: E402


def test_source_skeletons():
    assert skeletons.root_offsets(ROOT, "fox") == (
        0x6240, 0x6320, 0x6a20, 0x6910, 0x6b10, 0x66b0, 0x6a20, 0x6910,
        0x6c10, 0x6d30, 0x6de0, 0x6e90, 0x6d30, 0x6de0, 0x6e90, 0x7020)
    contexts = skeletons.contexts(ROOT)
    for name, sid in skeletons.PROGRAMS:
        ctx = contexts[(f"{name}_skeleton{sid}", "high")]
        assert tuple(root[0] for root in ctx["roots"]) == skeletons.root_offsets(ROOT, name, sid)
        assert ctx["triangles"] and ctx["dense_vertices"]
        assert all(run[2] == 0 for run in ctx["runs"])  # independent live matrices
        assert contexts[(f"{name}_skeleton{sid}", "low")] is ctx


def test_program_selection(tmp_path):
    text = read_split(ROOT / "src/nds/nds_renderer_assets.c")
    code = r'''
#include <assert.h>
#include <stddef.h>
typedef unsigned u32; typedef unsigned short u16; typedef unsigned char u8;
#define NDS_NATIVE_FIGHTER_OWNER_COUNT 2
#define NDS_RENDERER_NATIVE_FIGHTER_OWNER_MARIO 0
#define NDS_RENDERER_NATIVE_FIGHTER_OWNER_FOX 1
typedef struct { int unused; } NDSNativeFighterRuntimeTables;
typedef struct { u32 root_offset; u16 first_epoch,tail_state_first,source_command_count;
 u8 epoch_count,tail_state_count,tail_sync_count,light_preamble; } NDSNativeRoot;
typedef struct { const NDSNativeFighterRuntimeTables *tables; const NDSNativeRoot *roots;
 u32 root_count; const u8 *cross_palette_slots; const u32 (*root_light_preambles)[2];
 u32 root_light_preamble_count,asset_data_size; } NDSNativeFighterOwnerRuntime;
static u8 sNdsNativeFighterRootPrograms[2],sNdsSkeletonCrossSlots[32];
static NDSNativeRoot canonical_roots[2] = {{10},{20}};
static NDSNativeFighterOwnerRuntime canonical = {NULL,canonical_roots,2};
static const NDSNativeFighterOwnerRuntime *ndsRendererNativeFighterCanonicalOwnerForDetail(u32 s,u32 d)
 { (void)s;(void)d;return &canonical; }
/* The P4 contents' root programs (nds_renderer_owner_tables.c): none here. */
typedef struct { const NDSNativeFighterOwnerRuntime *owners[2]; const u8 *parents;
 const u8 *cross; const u8 *bindings[2]; } NDSP4RootProgram;
static const NDSP4RootProgram *ndsP4RootPrograms(u32 slot,u32 *count)
 { (void)slot;*count=0;return NULL; }
static u32 ndsP4SelectRootProgram(u32 s,u32 d,const u32 *r,u32 n,
 const NDSP4RootProgram *p,u32 c,u32 *tried)
 { (void)s;(void)d;(void)r;(void)n;(void)p;(void)c;(void)tried;return 0xff; }
'''
    code += '\n#include "' + (ROOT / "src/nds/generated/nds_native_skeletons.generated.inc").as_posix() + '"\n'
    start = text.index("static const NDSNativeFighterOwnerRuntime *\nndsRendererNativeFighterOwnerForProgramDetail(")
    code += text[start:text.index("\n}", start) + 2]
    for name in ("ndsRendererNativeFighterSetRootProgram", "ndsRendererNativeFighterSelectRootProgram"):
        code += function(text, name)
    code += r'''
int main(void) {
 for(u32 slot=0;slot<2;slot++) for(u32 detail=0;detail<2;detail++) {
    const NDSNativeFighterOwnerRuntime *sk=ndsNativeSkeletonOwner(slot,1);
    u32 roots[32], tried;
    for(u32 i=0;i<sk->root_count;i++) roots[i]=sk->roots[i].root_offset;
    assert(ndsRendererNativeFighterSelectRootProgram(slot,detail,roots,sk->root_count,&tried)==0xfe);
    ndsRendererNativeFighterSetRootProgram(slot,0xfe);
    assert(sNdsNativeFighterRootPrograms[slot]==0xfe);
    assert(ndsRendererNativeFighterOwnerForProgramDetail(slot,detail,0xfe)==sk);
    assert(ndsRendererNativeFighterSelectRootProgram(slot,detail,roots,sk->root_count-1,&tried)==0xff);
    for(u32 i=0;i<sk->root_count;i++) {
        roots[i]^=8;
        assert(ndsRendererNativeFighterSelectRootProgram(slot,detail,roots,sk->root_count,&tried)==0xff);
        roots[i]^=8;
    }
    ndsRendererNativeFighterSetRootProgram(slot,123);
    assert(sNdsNativeFighterRootPrograms[slot]==0);
    roots[0]=10;roots[1]=20;
    assert(ndsRendererNativeFighterSelectRootProgram(slot,detail,roots,2,&tried)==0);
 }
 assert(ndsRendererNativeFighterSelectRootProgram(2,0,NULL,0,NULL)==0xff);
 return 0;
}
'''
    src, exe = tmp_path / "skeleton.c", tmp_path / "skeleton.exe"
    src.write_text(code)
    subprocess.run([shutil.which("gcc"), "-std=c11", "-O2", str(src), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)


def test_creation_residency(tmp_path):
    code = r'''
#include <assert.h>
#include <stddef.h>
typedef unsigned u32;
#define FALSE 0
#define NDS_PIKACHU 1
#define NDS_NATIVE_IMAGE_OWNER_SLOTS 25
#define NDS_NATIVE_IMAGE_SLOT_PIKACHU 5
#define NDS_NATIVE_IMAGE_OWNER_SLOTS_ALL NDS_NATIVE_IMAGE_OWNER_SLOTS
enum { nFTKindMario=0,nFTKindFox=1,nFTKindPikachu=9 };
enum { nFTPlayerKindDemo=3,nFTPartsDetailHigh=1,nFTPartsDetailLow=2 };
enum { nSCKindPlayersVS=16,nSCKindVSBattle=22,nSCKindVSResults=24 };
typedef struct { int fkind,pkind,player,detail; } FTDesc;
static struct { int scene_curr; } gSCManagerSceneData;
static u32 slots[4],details[4],count;
static const void *(*gNdsFighterPreviewClip)(u32,const void *,u32 *);   /* no select runs */
int ndsRendererNativeEnsureOwnerImage(u32 s,u32 d) { slots[count]=s;details[count++]=d;return 1; }
/* Pikachu has an image (Mario and Fox draw from static tables); no content, nobody
 * kept low. */
static u32 ndsFTManagerImageSlotForPlayer(int player,int fkind)
 { (void)player;return (fkind==nFTKindPikachu)?NDS_NATIVE_IMAGE_SLOT_PIKACHU:NDS_NATIVE_IMAGE_OWNER_SLOTS_ALL; }
static int ndsP4ContentLowDetailOnly(int player) { (void)player;return 0; }
static int ndsFTManagerLowDetailOnly(int player) { (void)player;return 0; }
'''
    code += function((ROOT / "src/import/battleship_ftmanager.c").read_text(), "ndsFTManagerEnsureOwnerImages")
    code += r'''
int main(void) {
 FTDesc d={nFTKindPikachu,nFTPlayerKindDemo,0,nFTPartsDetailHigh};
 gSCManagerSceneData.scene_curr=nSCKindVSResults;
 ndsFTManagerEnsureOwnerImages(&d);
 assert(count==1 && slots[0]==5 && details[0]==0);
 count=0;gSCManagerSceneData.scene_curr=99;
 ndsFTManagerEnsureOwnerImages(&d);assert(count==2 && details[1]==1);
 count=0;gSCManagerSceneData.scene_curr=nSCKindVSBattle;d.pkind=1;
 ndsFTManagerEnsureOwnerImages(&d);assert(count==1 && details[0]==0);
 count=0;d.detail=nFTPartsDetailLow;
 ndsFTManagerEnsureOwnerImages(&d);assert(count==2 && details[1]==1);
 count=0;d.fkind=nFTKindFox;
 ndsFTManagerEnsureOwnerImages(&d);assert(count==0);     /* his bones come last of all */
 count=0;d.pkind=nFTPlayerKindDemo;
 ndsFTManagerEnsureOwnerImages(&d);assert(count==0);
 ndsFTManagerEnsureOwnerImages(NULL);assert(count==0);
 return 0;
}
'''
    src, exe = tmp_path / "residency.c", tmp_path / "residency.exe"
    src.write_text(code)
    subprocess.run([shutil.which("gcc"), "-std=c11", str(src), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)


def body(text, name):
    start = re.search(r"^[A-Za-z][^;{}()]*\b" + name + r"\([^;{}]*\)\s*\{", text, re.M).start()
    return text[start:text.index("\n}", start) + 3]


def run(tmp_path, code):
    src, exe = tmp_path / "bones.c", tmp_path / "bones.exe"
    src.write_text(code)
    subprocess.run([shutil.which("gcc"), "-std=c11", "-O2", str(src), "-o", str(exe)], check=True)
    return subprocess.run([str(exe)], check=True, capture_output=True, text=True).stdout.split()


def test_the_bones_load_last_and_only_with_room(tmp_path):
    """Behind the battle's large blocks, for each fighter who has some, while NDS_BATTLE_KEEP_FREE stays."""
    text = (ROOT / "src/import/battleship_ftmanager.c").read_text(encoding="utf-8")
    keep = re.search(r"^#define NDS_BATTLE_KEEP_FREE .*$", (ROOT / "include/nds/nds_battle.h").read_text(encoding="utf-8"), re.M)[0]
    code = r'''
#include <assert.h>
#include <stddef.h>
#include <stdint.h>
typedef unsigned u32; typedef int s32, sb32;
#define TRUE 1
#define FALSE 0
#define NDS_COLD
#define NDS_NATIVE_IMAGE_SLOT_MARIO_SKELETON1 24u
#define NDS_NATIVE_IMAGE_SLOT_FOX_SKELETON1 25u
#define NDS_NATIVE_IMAGE_OWNER_SLOTS_ALL 45u
enum { nFTKindMario=0,nFTKindFox=1,nFTKindKirby=8 };
enum { nGCCommonLinkIDFighter=3 };
typedef struct { int fkind; u32 nds_p4_content; } FTStruct;
typedef struct GObj { struct GObj *link_next; FTStruct *fp; } GObj;
#define ftGetStruct(g) ((g)->fp)
static GObj *gGCCommonLinks[8];
static struct { char *ptr,*end; } gSYTaskmanGeneralHeap;
static char heap[1<<20]; static u32 loaded, asked;
static u32 ndsRendererNativeOwnerImageSize(u32 s,u32 d) { assert(d==0u); return s==24u ? 7436u : 6740u; }
static s32 ndsRendererNativeOwnerImageResident(u32 s,u32 d) { assert(d==0u); return (loaded>>(s-24u))&1u; }
static s32 ndsRendererNativeEnsureOwnerImage(u32 s,u32 d)
{ asked++; if (!((loaded>>(s-24u))&1u)) gSYTaskmanGeneralHeap.ptr+=ndsRendererNativeOwnerImageSize(s,d); loaded|=1u<<(s-24u); return 1; }
''' + keep + "\n" + "\n".join(body(text, name) for name in (
        "ndsFTManagerSkeletonSlot", "ndsFTManagerSkeletonLoaded", "ndsFTManagerPrepareSkeletons")) + r'''
static FTStruct who[4]; static GObj gobj[4];
static void match(int n,const int *kind,const u32 *content,u32 free_bytes)
{
    for (int i=0;i<n;i++) { who[i].fkind=kind[i]; who[i].nds_p4_content=content[i]; gobj[i].fp=&who[i]; gobj[i].link_next=i+1<n?&gobj[i+1]:NULL; }
    gGCCommonLinks[nGCCommonLinkIDFighter]=n?&gobj[0]:NULL;
    gSYTaskmanGeneralHeap.end=heap+sizeof(heap); gSYTaskmanGeneralHeap.ptr=gSYTaskmanGeneralHeap.end-free_bytes;
    loaded=asked=0u; ndsFTManagerPrepareSkeletons();
}
int main(void)
{
    const u32 none[4]={0,0,0,0}, contents[4]={0,9,0,13};
    const int four[4]={nFTKindMario,nFTKindKirby,nFTKindFox,nFTKindMario}, guests[4]={nFTKindKirby,nFTKindMario,nFTKindKirby,nFTKindFox};
    match(4,four,none,1u<<20); assert(loaded==3u);              /* whoever hits: nobody else is asked about */
    assert(ndsFTManagerSkeletonLoaded(&who[0]) && !ndsFTManagerSkeletonLoaded(&who[1]) && ndsFTManagerSkeletonLoaded(&who[2]));
    match(4,four,none,NDS_BATTLE_KEEP_FREE+7436u); assert(loaded==1u);
    assert((u32)(gSYTaskmanGeneralHeap.end-gSYTaskmanGeneralHeap.ptr)==NDS_BATTLE_KEEP_FREE);
    assert(ndsFTManagerSkeletonLoaded(&who[0]) && !ndsFTManagerSkeletonLoaded(&who[2]));
    match(4,four,none,NDS_BATTLE_KEEP_FREE+7435u); assert(loaded==2u);  /* room for the smaller one alone */
    match(4,four,none,NDS_BATTLE_KEEP_FREE); assert(asked==0u);
    match(4,guests,contents,1u<<20); assert(asked==0u);         /* a content's parent is not the content */
    loaded=3u; assert(!ndsFTManagerSkeletonLoaded(&who[1]) && !ndsFTManagerSkeletonLoaded(&who[3]));
    match(1,four,none,1u<<20); assert(asked==0u);               /* a board: nobody hits him */
    match(0,four,none,1u<<20); assert(asked==0u);
    return 0;
}
'''
    run(tmp_path, code)


def test_the_hits_script_is_the_same_on_every_console(tmp_path):
    """The scripts with bones and without make their sparks at different ticks, and every spark draws random numbers. So
    the choice between them goes by the fighter; whether his bones are loaded here must not change it."""
    source = ROOT / "decomp/BattleShip-main/decomp/src"
    table = re.search(r"dFTParamSkeletonColAnimIDs\[[^\]]*\]\s*=\s*(\{.*?\});", (source / "ft/ftparam.c").read_text(errors="replace"), re.S)[1]
    text = (ROOT / "src/port/reloc_backend_source_shims.c").read_text(encoding="utf-8")
    code = r'''
#include <stddef.h>
#include <stdio.h>
typedef unsigned u32; typedef int s32, sb32;
#define TRUE 1
#define FALSE 0
enum { nFTKindMario=0,nFTKindFox=1 };
enum { nGMColAnimFighterDamageElectricCommonStart=0x10,nGMColAnimFighterDamageElectricSkeletonStart=0x14 };
typedef struct { int fkind; u32 nds_p4_content; } FTStruct;
typedef struct { FTStruct *fp; } GObj;
#define ftGetStruct(g) ((g)->fp)
static int here, chosen;                                        /* are the bones in this console's memory? */
sb32 ndsFTManagerSkeletonReady(s32 fkind) { return here && fkind<2; }
sb32 ndsFTManagerSkeletonLoaded(const FTStruct *fp) { return here && fp->fkind<2; }
static sb32 ftParamCheckSetFighterColAnimID(GObj *g,s32 id,s32 unused) { (void)g;(void)unused; chosen=id; return TRUE; }
static const s32 source[] = ''' + table + ";\n" + body(text, "ftParamCheckSetSkeletonColAnimID") + r'''
int main(void)
{
    int apart=0, wrong=0, kind, level; u32 content;
    for (kind=0;kind<(int)(sizeof(source)/sizeof(source[0]));kind++) for (content=0;content<20;content+=5) for (level=-1;level<5;level++) {
        FTStruct f={kind,content}; GObj g={&f}; int id[2];
        for (here=0;here<2;here++) { chosen=-1; ftParamCheckSetSkeletonColAnimID(&g,level); id[here]=chosen; }
        apart+=id[0]!=id[1];
        /* As the source has it, but for the fighters whose bones are owed: they flash without. */
        if (level<0||level>3) wrong+=id[0]!=-1;
        else wrong+=id[0]!=((kind<2&&content==0)?source[kind]:0x10)+level;
    }
    printf("%d %d\\n",apart,wrong);
    return 0;
}
'''.replace("\\\\n", "\\n")
    apart, wrong = map(int, run(tmp_path, code))
    assert apart == 0, "the script depends on this console's memory"
    assert wrong == 0


def test_the_drawing_asks_whether_the_bones_are_there():
    """colanim.skeleton_id is the tick's; the drawing reads it by way of ndsFighterSkeletonShown alone."""
    for name in ("renderer_adapter_fighter.c", "renderer_fighter_lean.c", "renderer_fighter_steady.c", "renderer_fighter_magnify.c"):
        text = re.sub(r"/\*.*?\*/", "", (ROOT / "src/port" / name).read_text(encoding="utf-8"), flags=re.S)
        assert "skeleton_id" not in text, name
    shown = (ROOT / "src/import/battleship_ftdisplaymain.c").read_text(encoding="utf-8")
    assert re.search(r"#define skeleton_id skeleton_id \? ndsFighterSkeletonShown\(fp\) : 0u\n#include [^\n]*ftdisplaymain\.c", shown)
