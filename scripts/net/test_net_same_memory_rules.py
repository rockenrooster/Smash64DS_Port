"""What a wireless match decides by the free heap, every console decides alike (2026-12-24).

What is free during a match goes by the pictures a console has drawn: a fighter's spare list
takes 17,680 bytes of the battle's heap at the first picture that needs one. Two loads asked for
it. Sudden Death's letters, 32 KB, came if the battle had left room for them: on one console and
not on another, their heaps differ, and the first digest ends the match. Sonic's plane, if the
load had no room for it, was asked for again at his entrance."""
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/menus'))
from source_test_helpers import function


def text(path):
    return (ROOT / path).read_text(encoding='utf-8')


SESSION = text('src/nds/net/nds_net_session.c')
BATTLE = text('src/import/battleship_scvsbattle.c')
P4 = text('src/port/nds_p4.c')
PREAMBLE = text('src/nds/nds_renderer_preamble.c')
PACKET = text('src/nds/nds_renderer_native_fighter_packet.c')

STUB = r'''
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
typedef uint32_t u32; typedef int32_t s32; typedef int32_t sb32; typedef uint8_t u8; typedef float f32;
#define TRUE 1
#define FALSE 0
#define NDS_COLD
#define ARRAY_COUNT(a) (sizeof(a) / sizeof((a)[0]))
#define NDS_NET_PORTS 4u
#define NDS_NET_SESSION_OFF 0u
#define NDS_NET_SESSION_RUNNING 2u
static u32 gNdsNetSessionState, sNetHostPort;
static struct { void *start, *ptr, *end; } gSYTaskmanGeneralHeap;
'''


def compiled(code):
    with tempfile.TemporaryDirectory() as folder:
        source, exe = Path(folder) / 'rules.c', Path(folder) / 'rules.exe'
        source.write_text(code, encoding='utf-8')
        built = subprocess.run(['gcc', '-std=gnu11', '-Wno-int-to-pointer-cast', str(source), '-o', str(exe)],
                               capture_output=True, text=True)
        if built.returncode != 0:
            raise AssertionError(built.stderr[:3000])
        return subprocess.run([str(exe)], capture_output=True, text=True, timeout=60).stdout.split()


def defines(source, *names):
    return ''.join(re.search(r'^#define %s\b.*?(?<!\\)\n' % n, source, re.M | re.S).group(0) for n in names)


def net(*names):
    """These functions of the session, as far as it has them."""
    return ''.join(function(SESSION, n) + '\n' for n in names if re.search(r'^\S.*\b%s\(' % n, SESSION, re.M))


LETTERS = r'''
typedef struct { struct { void *arena_start; u32 arena_size; void (*func_update)(void); } scene_setup; void (*func_start)(void); } SYTaskmanSetup;
static void ndsBaseSCVSBattleFuncUpdate(void) {} static void scVSBattleFuncUpdate(void) {}
static void ndsBaseSCVSBattleStartBattle(void) {} static void scVSBattleStartBattle(void) {}
static void ndsBaseSCVSBattleStartSuddenDeath(void) {} static void scVSBattleStartSuddenDeath(void) {}
static void *ndsTaskmanArenaStart(void) { return NULL; } static u32 ndsTaskmanArenaSize(void) { return 0xcdc00u; }
static u32 ndsNetBattleArenaBytes(u32 own) { return own; }
static u32 gNdsSCVSBattleLifecycleArenaAdapterCount;
static struct { sb32 is_suddendeath; } gSCManagerSceneData = { TRUE };
static const u32 llIFCommonAnnounceCommonFileID = 7u;   /* its address is the id */
static u32 dGMCommonFileIDs[2]; static void *gGMCommonFiles[2]; static u32 loaded;
static void ndsSCVSBattleReadAhead(void) {}
static size_t lbRelocGetAllocSize(u32 *ids, u32 count) { (void)ids; return count * 32496u; }
static void *syTaskmanMalloc(size_t size, u32 align) { (void)size; (void)align; return NULL; }
static void lbRelocLoadFilesExtern(u32 *ids, u32 count, void **files, void *heap) { (void)ids; (void)files; (void)heap; loaded = count; }
static void scManagerFuncUpdate(SYTaskmanSetup *setup);
'''
LETTERS_MAIN = r'''
static void scManagerFuncUpdate(SYTaskmanSetup *setup) { (void)setup; ndsSCVSBattleLoadCommonFiles(); }
/* A console whose battle had `setup` bytes free at its first digest and `own` at its end. */
static u32 letters(u32 state, u32 setup, u32 own)
{
    SYTaskmanSetup sudden = { { NULL, 0u, ndsBaseSCVSBattleFuncUpdate }, ndsBaseSCVSBattleStartSuddenDeath };

    gNdsNetSessionState = state;
    dGMCommonFileIDs[1] = (u32)(uintptr_t)&llIFCommonAnnounceCommonFileID;
    gSYTaskmanGeneralHeap.start = NULL;
    gSYTaskmanGeneralHeap.end = (void *)(uintptr_t)0xcdc00u;
    gSYTaskmanGeneralHeap.ptr = (void *)(uintptr_t)(0xcdc00u - setup);
    (void)ndsNetSetupDigest();
    gSYTaskmanGeneralHeap.ptr = (void *)(uintptr_t)(0xcdc00u - own);
    ndsSCVSBattleManagerFuncUpdate(&sudden);
    return loaded - 1u;
}
int main(void)
{
    static const u32 setups[] = { 130000u, 200000u, 500000u };
    u32 i, spares;

    for (i = 0u; i < 3u; i++)
        for (spares = 0u; spares <= 4u; spares++)
            printf("%u ", letters(NDS_NET_SESSION_RUNNING, setups[i], 125000u - (spares * 17680u)));
    /* One console alone goes by what it has: 32,496 for the letters and 25 KB. */
    printf("%u %u\n", letters(NDS_NET_SESSION_OFF, 130000u, 58096u), letters(NDS_NET_SESSION_OFF, 500000u, 58095u));
    return 0;
}
'''
PLANE = r'''
typedef struct { u32 nds_p4_content; } FTStruct;
static void *slot, *file; static u32 asked, retired, gNdsP4EntryDeferDeclines;
static void **ndsP4EntryFileSlot(const FTStruct *fp) { (void)fp; return &slot; }
static sb32 ndsP4EntryFileLoad(const FTStruct *fp, void **to, u32 later) { (void)fp; (void)later; asked++; *to = file; return (file != NULL) ? TRUE : FALSE; }
void ndsRendererEntryP4RetireEntries(void **storage) { (void)storage; retired++; }
'''
PLANE_MAIN = r'''
static void entrance(u32 state, void *has, void *room)
{
    FTStruct sonic = { 13u };

    gNdsNetSessionState = state; slot = has; file = room; asked = retired = 0u;
    ndsP4EntryFileEnsure(&sonic);
    printf("%u%u%u ", asked, (slot != NULL) ? 1u : 0u, retired);
}
int main(void)
{
    int plane;

    entrance(NDS_NET_SESSION_RUNNING, NULL, &plane);    /* refused at the load, and this console has room now */
    entrance(NDS_NET_SESSION_RUNNING, NULL, NULL);      /* this one has none */
    entrance(NDS_NET_SESSION_RUNNING, &plane, NULL);    /* it came with the load */
    entrance(NDS_NET_SESSION_OFF, NULL, &plane);
    entrance(NDS_NET_SESSION_OFF, NULL, NULL);
    return 0;
}
'''


class NetSameMemoryRulesTests(unittest.TestCase):
    def test_sudden_deaths_letters(self):
        code = STUB + LETTERS + 'static u32 sNetSetupFree, sNdsSCVSBattleLastBattleFree;\n' + \
            defines(SESSION, *(n for n in ('NDS_NET_BATTLE_TAKES',) if n in SESSION)) + \
            defines(BATTLE, 'NDS_SCVSBATTLE_LETTERS_KEEP_FREE') + net('ndsNetSetupDigest', 'ndsNetBattleHeapLeft') + \
            function(BATTLE, 'ndsSCVSBattleLoadCommonFiles') + '\n' + function(BATTLE, 'ndsSCVSBattleManagerFuncUpdate') + LETTERS_MAIN
        out = compiled(code)
        for i, setup in enumerate((130000, 200000, 500000)):
            consoles = out[i * 5:i * 5 + 5]
            self.assertEqual(len(set(consoles)), 1, f'{setup} bytes free at the first digest, 0 to 4 spares: {consoles}')
        self.assertEqual((out[0], out[5], out[10]), ('0', '1', '1'))
        self.assertEqual(out[15:], ['1', '0'])

    def test_the_figure_holds_the_spares(self):
        words = {n: int(v) for n, v in re.findall(r'^#define (NDS_FIGHTER_PACKET_(?:SLOTS|ARENA_WORDS)) (\d+)u', PREAMBLE, re.M)}
        self.assertIn('#define NDS_FTR_LEAN_HALF_WORDS (NDS_FTR_LEAN_REGION_WORDS / 2u)', PACKET)
        spare = words['NDS_FIGHTER_PACKET_ARENA_WORDS'] // words['NDS_FIGHTER_PACKET_SLOTS'] // 2 * 4
        leave = re.search(r'^#define NDS_FTR_LEAN_SPARE_KEEP_FREE \(25600u \+ (\d+)u\)', PACKET, re.M)
        figure = re.search(r'^#define NDS_NET_BATTLE_TAKES \(\((\d+)u \* (\d+)u\) \+ (\d+)u\)', SESSION, re.M)
        self.assertEqual([int(x) for x in figure.groups()], [4, spare, int(leave.group(1))])

    def test_sonics_plane(self):
        out = compiled(STUB + PLANE + net('ndsNetSessionHostPort') + function(P4, 'ndsP4EntryFileEnsure') + PLANE_MAIN)
        self.assertEqual(out[0], out[1], 'a console with room at his entrance, and one without')
        self.assertEqual(out[:3], ['001', '001', '010'])
        self.assertEqual(out[3:], ['110', '101'])


if __name__ == '__main__':
    unittest.main()
