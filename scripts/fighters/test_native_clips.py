"""native_clips.py against the game's own walk over an event32 script.

ndsAObjEvent32PlanStream (src/import/battleship_sys_objanim.c), which finds the
command words of a script and refuses one it does not know, is compiled for the
host out of the source and walks every event32 clip of the original cast, and
made-up ones with the commands no clip has: it must name exactly the words
native_clips.py converts. The two conversions themselves, a command's and a curve
header's, are compiled the same way.
"""
import random
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts" / "menus"))
sys.path.insert(0, str(ROOT / "scripts" / "fighters"))
import native_clips  # noqa: E402
from source_test_helpers import function  # noqa: E402

OBJANIM = ROOT / "src" / "import" / "battleship_sys_objanim.c"
NORMALIZE = ROOT / "src" / "port" / "reloc_backend_normalize.c"
OBJDEF = ROOT / "decomp/BattleShip-main/decomp/src/sys/objdef.h"
O2R = ROOT / "decomp/BattleShip-main/BattleShip_o2r"
LISTS = ROOT / "mk" / "nitrofs_files.mk"


def _compiler():
    for name in ("clang", "gcc", "cc"):
        path = shutil.which(name)
        if path:
            return path
    return None


def clip_files() -> list[Path]:
    """The clips the build converts (NDS_NATIVE_CLIP_FILES)."""
    text = LISTS.read_text()
    names = re.search(r"NDS_FTANIM_STREAM_AOBJ32_FILES := \\\n((?:.*\\\n)*.*)", text)[1].replace("\\", " ").split()
    boss = re.search(r"export NDS_NATIVE_CLIP_FILES := \$\(NDS_FTANIM_STREAM_AOBJ32_FILES\) \\\n"
                     r"\t\$\(addprefix (\S+),\\\n([\d \t]+)\)", text)
    return [O2R / name for name in names] + [O2R / (boss[1] + n) for n in boss[2].split()]


def container(words, intern):
    return (bytes(4) + b"OLER" + bytes(56) +
            struct.pack("<IHHII", 7, intern, 0xFFFF, 0, 4 * len(words)) +
            struct.pack(f">{len(words)}I", *words))


def made_up(rnd) -> bytes:
    """A clip of one joint: every command in some order, a jump over junk, the end."""
    words, pointers = [0], {0: 1}
    ops = [2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 15, 16, 17, 13, 13]
    rnd.shuffle(ops)
    for op in ops:
        flags = rnd.getrandbits(10)
        words.append(op << 25 | flags << 15 | rnd.getrandbits(15))
        count = bin(flags).count("1") * {5: 2, 6: 2}.get(op, op in (3, 4, 7, 8, 9, 10, 11, 17))
        words += [rnd.getrandbits(32) for _ in range(count)]
        if op == 13:
            pointers[len(words)] = None
            words.append(0)
    for op in (1, 14):
        words += [op << 25 | rnd.getrandbits(25), 0]
        pointers[len(words) - 1] = len(words) + 2
        words += [rnd.getrandbits(32), rnd.getrandbits(32)]
    words.append(0)
    for slot in [s for s, t in pointers.items() if t is None]:
        pointers[slot] = len(words)
        words += [rnd.getrandbits(32) for _ in range(6)]
    slots = sorted(pointers)
    for slot, following in zip(slots, slots[1:] + [0xFFFF]):
        words[slot] = following << 16 | pointers[slot]
    return container(words, 0)


def _program() -> str:
    text = OBJANIM.read_text()
    walk = "\n".join(function(text, name) for name in (
        "ndsAObjEvent32NativeWord", "ndsAObjEvent32CountFlags", "ndsAObjEvent32FindPlanned",
        "ndsAObjEvent32PlanStream")).replace("command[1].p", "(image + command[1].u)")
    curve = function(NORMALIZE.read_text(), "ndsRelocSYInterpDescHeaderNative")
    opcodes = re.search(r"\n([^{}]*nGCAnimEvent32End,[^{}]*)\}", OBJDEF.read_text())[1]
    return r'''
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
typedef uint8_t u8; typedef uint32_t u32; typedef int32_t s32; typedef int sb32;
#define TRUE 1
#define FALSE 0
typedef union { u32 u; } AObjEvent32;
#define NDS_AOBJ_EVENT32_RAM_BASE ((uintptr_t)0)
#define NDS_AOBJ_EVENT32_RAM_END UINTPTR_MAX
#define NDS_AOBJ_EVENT32_BRANCH_DEPTH_MAX 16u
typedef enum { nNDSAObjEvent32OwnerDObj, nNDSAObjEvent32OwnerMObj, nNDSAObjEvent32OwnerCObj } NDSAObjEvent32OwnerKind;
typedef struct { AObjEvent32 *first, *last; u32 plan_start, plan_end; } NDSAObjEvent32PlanSegment;
typedef struct { u32 main, recent; } NDSAObjEvent32Cursor;
enum {''' + opcodes + r'''};
static AObjEvent32 *image, *plan[65536];
static u32 words, sNdsAObjEvent32PlanCount, sNdsAObjEvent32PlanSegmentCount;
static u32 sNdsAObjEvent32NormalizedCount, gNdsAObjEvent32PlanHighWater, sNdsAObjEvent32Keys[65536];
static NDSAObjEvent32PlanSegment sNdsAObjEvent32PlanSegments[NDS_AOBJ_EVENT32_BRANCH_DEPTH_MAX + 1u];
/* The plan holds 32-bit addresses; here, word indices. */
static AObjEvent32 *ndsAObjEvent32PlanCommand(u32 i) { return plan[i]; }
static u32 ndsAObjEvent32LowerBound(u32 word) { (void)word; return 0u; }
static u32 ndsAObjEvent32RecentLowerBound(u32 word) { (void)word; return 0u; }
static s32 ndsAObjEvent32FindFrom(NDSAObjEvent32Cursor *at, const AObjEvent32 *c) { (void)at; (void)c; return -1; }
static u32 ndsAObjEvent32WordSig(u32 word) { return word & 0xffu; }
static sb32 ndsAObjEvent32PlanReserve(void) { plan[sNdsAObjEvent32PlanCount] = NULL; return TRUE; }
static sb32 ndsAObjEvent32Reject(u32 reason, AObjEvent32 *c, NDSAObjEvent32OwnerKind k, u32 w)
{ (void)c; (void)k; printf("reject %u %08x\n", reason, w); return FALSE; }
static u32 ndsRelocLoadedBytesFrom(const void *p) { return (u32)((image + words - (const AObjEvent32 *)p) * 4); }
static s32 ndsRelocPointerRangeInLoadedFiles(const void *p, size_t n)
{ return ((const AObjEvent32 *)p >= image) && ((const char *)p + n <= (const char *)(image + words)); }
''' + curve + walk.replace(
        "sNdsAObjEvent32PlanCount] = (u32)(uintptr_t)command;",
        "sNdsAObjEvent32PlanCount] = 0u; plan[sNdsAObjEvent32PlanCount] = command;") + r'''
/* stdin: words of the image, scripts, then those; then pairs to convert. */
int main(void)
{
    u32 scripts, i, w;
    while (scanf("%u %u", &words, &scripts) == 2 && words != 0u)
    {
        u32 start[64];
        image = malloc(words * sizeof(*image));
        for (i = 0u; i < scripts; i++) { if (scanf("%u", &start[i]) != 1) return 1; }
        for (i = 0u; i < words; i++) { if (scanf("%x", &image[i].u) != 1) return 1; }
        for (i = 0u; i < scripts; i++)
        {
            u32 k;
            sNdsAObjEvent32PlanCount = sNdsAObjEvent32PlanSegmentCount = 0u;
            if (ndsAObjEvent32PlanStream(image + start[i], nNDSAObjEvent32OwnerDObj, 0u) == FALSE) { return 2; }
            for (k = 0u; k < sNdsAObjEvent32PlanCount; k++)
            {
                printf("%u ", (u32)(plan[k] - image));
                /* The curve ndsAObjEvent32FixInterpDescs turns. */
                if (((plan[k]->u >> 25) & 0x7fu) == nGCAnimEvent32SetInterp) { printf("c%u ", plan[k][1].u); }
            }
        }
        printf("\n");
        free(image);
    }
    while (scanf("%x", &w) == 1)
    { printf("%x %x\n", ndsAObjEvent32NativeWord(w), ndsRelocSYInterpDescHeaderNative(w)); }
    return 0;
}
'''


class NativeClips(unittest.TestCase):
    def test_the_game_walks_the_same_commands(self):
        compiler = _compiler()
        if compiler is None:
            self.skipTest("no host C compiler")
        files = clip_files()
        if not files[0].exists():
            self.skipTest("the original clips are not there")
        self.assertEqual(len(files), 35)
        rnd = random.Random(32)
        names = [path.name for path in files] + ["made up"] * 200
        clips, text = [], []
        for blob in [path.read_bytes() for path in files] + [made_up(rnd) for _ in range(200)]:
            clip = native_clips.Clip(blob)
            clip.native()
            words = [clip.pointers.get(i, w) for i, w in enumerate(clip.words)]
            table = clip.table()
            text.append(f"{len(words)} {len(table)} " + " ".join(map(str, table)) + "\n" +
                        " ".join(f"{w:x}" for w in words))
            clips.append(clip)
        samples = [rnd.getrandbits(32) for _ in range(2000)]
        with tempfile.TemporaryDirectory() as d:
            source, program = Path(d) / "walk.c", Path(d) / "walk.exe"
            source.write_text(_program())
            built = subprocess.run([compiler, "-O1", "-w", str(source), "-o", str(program)],
                                   capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stderr[-2000:])
            run = subprocess.run([str(program)], capture_output=True, text=True,
                                 input="\n".join(text) + "\n0 0\n" + "\n".join(f"{w:x}" for w in samples))
        self.assertEqual(run.returncode, 0, run.stdout[-300:])
        lines = run.stdout.splitlines()
        for clip, name, line in zip(clips, names, lines):
            self.assertEqual({str(c) for c in clip.commands} | {f"c{c}" for c in clip.curves},
                             set(line.split()), name)
        for word, line in zip(samples, lines[len(clips):], strict=True):
            self.assertEqual([native_clips.native_word(word), native_clips.interp_header(word)],
                             [int(x, 16) for x in line.split()])

    def test_only_commands_and_curve_headers_change(self):
        files = clip_files()
        if not files[0].exists():
            self.skipTest("the original clips are not there")
        for path in files:
            blob = path.read_bytes()
            clip = native_clips.Clip(blob)
            new = clip.native()
            self.assertEqual(len(new), len(blob))
            self.assertEqual(struct.unpack_from("<I", new, native_clips.HEADER)[0],
                             clip.file_id | native_clips.NATIVE)
            changed = {(i - native_clips.DATA) // 4 for i in range(native_clips.DATA, len(blob))
                       if new[i] != blob[i]}
            self.assertLessEqual(changed, clip.commands | clip.curves, path.name)

    def test_a_clip_it_does_not_understand_is_refused(self):
        end, table = 0, 0xFFFF0001                  # the chain's last slot, naming word 1
        self.assertEqual(len(native_clips.Clip(container([table, end], 0)).native()), 88)
        for words in ([table, 40 << 25, end], [table, 4 << 25 | 3 << 15], [table, 1 << 25, 5], [0, end]):
            with self.assertRaises(native_clips.ClipError):
                native_clips.Clip(container(words, 0 if words[0] else 0xFFFF)).native()

    def test_the_list_is_asked_for_when_a_file_is_staged(self):
        """Not as the makefile is read: build.ps1 starts the inner make without the outer one's
        lists for Palutena's export, and Version B stopped there."""
        rules = (ROOT / "mk" / "rules_p4p5.mk").read_text()
        asks = [line for line in rules.splitlines() if "$(error NDS_NATIVE_CLIP_FILES" in line]
        self.assertEqual([line[:1] for line in asks], ["\t"])
        self.assertIn("\n$(NDS_NITROFS_RELOC_FILES): | native-clips-listed\n", rules)


if __name__ == "__main__":
    unittest.main()
