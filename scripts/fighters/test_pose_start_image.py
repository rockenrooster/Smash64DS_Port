"""A clip that begins at a whole frame takes the start image the pack keeps before it, and is then where the parser would be.

From 22 to 23 December 2026 no clip took its image at frame 0, where nearly all begin: ndsFtPoseBindTree asked
ndsF32BitsSmallInt, whose numbers begin at 1. Poses and states were right all the while, only some 20K ticks a status
change later, so nothing noticed. The console's own code (nds_ft_pose.c, nds_ft_pose_arm.s) runs here in an emulated ARM
(unicorn) over random clips, once with the image and once without: every joint must have the same bits after every tick,
and the image must have been taken, or not, as the first frame says."""
import pathlib
import random
import struct
import subprocess
import sys

import pytest

unicorn = pytest.importorskip('unicorn')
from unicorn import arm_const as reg

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts'))
import generate_battlepack_anim as pack

GCC = 'C:/devkitPro/devkitARM/bin/arm-none-eabi-'
DECOMP = ROOT / 'decomp/BattleShip-main/decomp/src'
pytestmark = pytest.mark.skipif(not (pathlib.Path(GCC + 'gcc.exe').exists() and DECOMP.exists()),
                                reason='needs devkitARM and the source tree')
SLOTS, TICKS = 24, 40
IMAGE, CLIP, OUT = 0x10000000, 0x10001000, 0x10010000

CONFIG = '''#pragma once
#define NDS_FT_POSE 1
#define NDS_FTANIM_TRACK_DISPATCH 1
#define NDS_DIAG(x) ((void)0)
'''
P4 = '''#pragma once
#include <nds_build_config.h>
#include <ft/fighter.h>
sb32 ndsP4HasStaticParts(const FTStruct *fp);
sb32 ndsP4StaticPartSkipsAnim(const FTStruct *fp, s32 id);
void ndsP4AnimLocksRestNow(FTStruct *fp);
'''
WRAM = '''#pragma once
extern unsigned char sWram[];
#define NDS_ARM9_WRAM_POSE_SLOTS 4u
#define NDS_ARM9_WRAM_POSE_SLOT_BYTES 4768u
#define NDS_ARM9_WRAM_POSE_BASE sWram
'''
DRIVER = r'''
#include <string.h>
#include <ft/fighter.h>
#include <sys/objman.h>
#include <nds/nds_ft_pose.h>
#include <nds/nds_anim_fixed.h>
#define JOINTS %d
unsigned char sWram[4 * 4768] __attribute__((aligned(256)));
volatile u32 gNdsTaskmanHeapGeneration = 1, gNdsCubicSaturations, gNdsObjAnimRunawayCount, gNdsObjAnimRunawayMask,
    gNdsObjAnimRunawayScript, gNdsObjAnimRunawayOpcode;
u32 gNdsAnimLandings;
static u8 sHeap[65536] __attribute__((aligned(8)));
static u32 sHeapUsed;
static FTStruct sFighter; static FTAttributes sAttr; static FTCommonPartContainer sParts; static DObjDesc sDesc[48];
static struct { GObj gobj; DObj dobj[JOINTS + 1]; FTParts parts[JOINTS + 1]; } sBody;
void *syTaskmanMalloc(size_t n, u32 a) { void *p = sHeap + sHeapUsed; (void)a; sHeapUsed += (n + 7) & ~7u; return p; }
u32 ndsAObjLiveCount(void) { return 0; }
const void *ndsAnimClipLandingEnd(const void *clip) { (void)clip; return NULL; }
void ndsAnimClipLandTo(const void *end) { (void)end; }
void ndsAnimPinsDropGObj(GObj *g) { (void)g; }
void ndsFtTrailSettle(const GObj *g) { (void)g; }
void ndsFtTrailDrop(const GObj *g) { (void)g; }
void ndsP4AnimLocksRestNow(FTStruct *fp) { (void)fp; }
sb32 ndsP4HasStaticParts(const FTStruct *fp) { (void)fp; return FALSE; }
sb32 ndsP4StaticPartSkipsAnim(const FTStruct *fp, s32 id) { (void)fp; (void)id; return FALSE; }
void *ndsRelocResolvePointerFromFileBase(const void *f, const void *p, size_t n) { (void)f; (void)p; (void)n; return NULL; }
void syInterpCubic(Vec3f *out, void *desc, f32 t) { (void)out; (void)desc; (void)t; }
FTStruct *ftGetStruct(GObj *g) { (void)g; return &sFighter; }
/* As battleship_ftanim.c's. */
s32 ndsFtAnimTargetQ(s16 arg, s32 track, sb32 rate)
{
    static const s8 shift[2][10] = { { 3, 3, 3, 0, 10, 10, 10, 0, 0, 0 }, { 3, 3, 3, 0, 7, 7, 7, -1, -1, -1 } };
    return ndsAnimArgToQ(arg, shift[rate != 0][track - nGCAnimTrackJointStart]);
}
s32 ndsFtAnimRecipQ30(u32 n) { return ndsAnimF32ToFixed(1.0f / (f32)n, 30); }
void armDCacheFlush(const void *p, u32 n) { (void)p; (void)n; }

/* The clip from `begin` on, `ticks` updates; each joint's nine values and the GObj's frame after every one. `owed`: the
 * body waits for the tick's end, as in a battle. */
void play(const u32 *image, const u8 *clip, u32 size, u32 count, f32 begin, u32 ticks, u32 owed, u32 *out)
{
    extern u32 gNdsFtPoseMayOwe; void ndsFtPoseSettleAll(void);
    u32 i, t, lo, hi;

    memset(&sBody, 0, sizeof(sBody));
    sBody.gobj.obj = &sBody.dobj[0];
    sFighter.attr = &sAttr; sAttr.commonparts_container = &sParts; sParts.commonparts[0].dobjdesc = sDesc;
    for (i = 0; i < 48; i++) sDesc[i].id = (i >= 44) ? DOBJ_ARRAY_MAX : 0;
    for (i = 0; i <= count; i++) {
        DObj *d = &sBody.dobj[i];
        d->parent_gobj = &sBody.gobj; d->anim_speed = 1.0F; d->anim_wait = AOBJ_ANIM_NULL;
        d->user_data.p = &sBody.parts[i]; sBody.parts[i].joint_id = i ? i + 1 : 0; /* two of the root's, then the body's */
        d->parent = i ? d - 1 : DOBJ_PARENT_NULL; d->child = (i < count) ? d + 1 : NULL;
    }
    gNdsFtPoseMayOwe = owed;
    if (!ndsFtPoseBindTree(&sBody.dobj[1], (void **)clip, clip, size, image, begin)) { out[0] = 0xdeadu; return; }
    for (t = 0; t < ticks; t++) {
        gNdsFtPoseMayOwe = owed;
        ndsFtPoseUpdate(&sBody.gobj, &sFighter, NULL, &lo, &hi);
        gNdsFtPoseMayOwe = 0; ndsFtPoseSettleAll();
        memcpy(out++, &sBody.gobj.anim_frame, 4);
        for (i = 1; i <= count; i++) {
            const DObj *d = &sBody.dobj[i];
            memcpy(out, &d->rotate.vec.f, 12); memcpy(out + 3, &d->translate.vec.f, 12); memcpy(out + 6, &d->scale.vec.f, 12);
            out += 9;
        }
    }
    ndsFtPoseRelease(&sBody.gobj);
}
''' % SLOTS
LAYOUT = '''ENTRY(play)
SECTIONS { . = 0x02000000; .text : { *(.text*) *(.itcm*) *(.glue*) *(.rodata*) } .ARM.exidx : { *(.ARM.exidx*) }
.data : { *(.data*) } .bss : { *(.bss*) *(COMMON) } }
'''


@pytest.fixture(autouse=True)
def quiet_faults():
    """The emulator commits its memory from a handler of its own faults, and pytest would print each."""
    import faulthandler
    on = faulthandler.is_enabled()
    faulthandler.disable()
    yield
    if on:
        faulthandler.enable()


def run(*command):
    r = subprocess.run([str(c) for c in command], capture_output=True, text=True)
    assert r.returncode == 0, r.stderr[-3000:]
    return r.stdout


def build(folder, change=None):
    """The console's code, or a copy with `change` made to nds_ft_pose.c, linked with the driver."""
    (folder / 'nds').mkdir(parents=True, exist_ok=True)
    for name, text in (('nds_build_config.h', CONFIG), ('nds/nds_p4.h', P4), ('nds/nds_arm9_wram.h', WRAM),
                       ('driver.c', DRIVER), ('layout.ld', LAYOUT)):
        (folder / name).write_text(text)
    pose = (ROOT / 'src/nds/nds_ft_pose.c').read_text(encoding='utf-8')
    if change is not None:
        assert pose.count(change[0]) == 1
        pose = pose.replace(*change)
    (folder / 'pose.c').write_text(pose, encoding='utf-8')
    flags = ['-std=gnu11', '-O2', '-ffunction-sections', '-fdata-sections', '-march=armv5te', '-mtune=arm946e-s', '-mthumb',
             '-w', '-D_LANGUAGE_C', '-DSSB64_TARGET_NDS', '-DREGION_US', '-DAVOID_UB', '-DARM9', f'-I{folder}',
             f'-I{ROOT}/include', f'-I{DECOMP}', f'-I{DECOMP}/sys', '-IC:/devkitPro/calico/include',
             '-IC:/devkitPro/libnds/include', '-include', folder / 'nds_build_config.h']
    for name in ('pose.c', 'driver.c'):
        run(GCC + 'gcc', *flags, '-c', folder / name, '-o', folder / (name + '.o'))
    run(GCC + 'gcc', '-march=armv5te', '-mthumb', '-c', ROOT / 'src/nds/nds_ft_pose_arm.s', '-o', folder / 'arm.o')
    elf = folder / 't.elf'
    run(GCC + 'gcc', '-march=armv5te', '-mthumb', '-nostartfiles', '-T', folder / 'layout.ld', '-Wl,--gc-sections',
        '-Wl,-u,play', '-Wl,--no-warn-rwx-segments', folder / 'driver.c.o', folder / 'pose.c.o', folder / 'arm.o', '-o', elf,
        '-lgcc', '-lc', '-lgcc')
    names = {l.split()[2]: int(l.split()[0], 16) for l in run(GCC + 'nm', elf).splitlines() if len(l.split()) == 3}
    return elf.read_bytes(), names


class Console:
    def __init__(self, elf, names):
        self.names, self.taken = names, 0
        self.mu = mu = unicorn.Uc(unicorn.UC_ARCH_ARM, unicorn.UC_MODE_ARM)
        mu.ctl_set_cpu_model(reg.UC_CPU_ARM_946)
        for at, size in ((0x02000000, 0x400000), (0x0e000000, 0x10000), (0x0f000000, 0x1000), (IMAGE, 0x100000)):
            mu.mem_map(at, size)
        headers, = struct.unpack_from('<I', elf, 28)
        for i in range(struct.unpack_from('<H', elf, 44)[0]):
            kind, offset, at, _, size, _, _, _ = struct.unpack_from('<8I', elf, headers + 32 * i)
            if kind == 1:
                mu.mem_write(at, elf[offset:offset + size])
        take = names['ndsFtPoseTakeJoints'] & ~1

        def count(*_):
            self.taken += 1
        mu.hook_add(unicorn.UC_HOOK_CODE, count, None, take, take)

    def play(self, clip, image, begin, owed):
        """(every value after every tick, how often an image was taken)"""
        mu, self.taken = self.mu, 0
        # The image lies right before the clip.
        mu.mem_write(CLIP - len(image), image)
        mu.mem_write(CLIP, clip)
        words = TICKS * (1 + 9 * SLOTS)
        mu.mem_write(OUT, bytes(4 * words))
        stack = 0x0e00f000
        mu.mem_write(stack, struct.pack('<fIII', begin, TICKS, owed, OUT))
        for r, v in ((reg.UC_ARM_REG_R0, CLIP - len(image) if image else 0), (reg.UC_ARM_REG_R1, CLIP),
                     (reg.UC_ARM_REG_R2, len(clip)), (reg.UC_ARM_REG_R3, SLOTS), (reg.UC_ARM_REG_SP, stack),
                     (reg.UC_ARM_REG_LR, 0x0f000000)):
            mu.reg_write(r, v)
        mu.emu_start(self.names['play'] | 1, 0x0f000000)
        return struct.unpack(f'<{words}I', mu.mem_read(OUT, 4 * words)), self.taken


def stream(r):
    """One joint's commands: values at once, then segments of some frames, then the end."""
    tracks = [i for i in range(10) if i != 3 and r.random() < 0.4] or [0]
    out = []

    def key(op, ids, payload=None):
        out.append(op | sum(32 << i for i in ids) | (0x8000 if payload is not None else 0))
        if payload is not None:
            out.append(payload)
        for i in ids:
            for _ in range({4: 2, 5: 2}.get(op, 1)):
                out.append(r.randrange(-900, 901) & 0xffff)
    key(r.choice((8, 10)), tracks)
    for _ in range(r.randint(1, 4)):
        key(r.choice((2, 4, 7, 9)), [i for i in tracks if r.random() < 0.8] or tracks, r.randint(pack.late_rule()[1] + 2, 14))
    out.append(0)
    return struct.pack(f'<{len(out)}H', *out)


def clips(seed, count):
    r = random.Random(seed)
    while count:
        table, streams = [], b''
        for _ in range(SLOTS):
            if r.random() < 0.15:
                table.append(0)
                continue
            streams += bytes(-len(streams) % 4)
            table.append(4 * SLOTS + len(streams))
            streams += stream(r)
        clip = struct.pack(f'<{SLOTS}I', *table) + streams
        clip += bytes(-len(clip) % 16)
        image = pack.start_image(clip, SLOTS, 8 * pack.IMAGE_MAX)
        if image:
            assert not pack.check_start_image(clip, SLOTS, image)
            count -= 1
            yield clip, image


def differences(console, seed=1, count=12):
    """What is wrong with the images, over clips at three first frames, with the body owed and not."""
    wrong = []
    for n, (clip, image) in enumerate(clips(seed, count)):
        for begin, wanted in ((0.0, True), (1.0, True), (0.5, False)):
            for owed in (0, 1):
                parsed, none = console.play(clip, b'', begin, owed)
                copied, taken = console.play(clip, image, begin, owed)
                assert parsed[0] != 0xdead and any(parsed) and none == 0
                if copied != parsed:
                    wrong.append((n, begin, owed, 'another pose'))
                if (taken != 0) != wanted:
                    wrong.append((n, begin, owed, f'image taken {taken} times'))
    return wrong


def test_a_clip_at_a_whole_frame_takes_its_image(tmp_path):
    assert differences(Console(*build(tmp_path))) == []


def test_the_mistake_of_december_is_noticed(tmp_path):
    broken = build(tmp_path, ('if (((bits << 1) == 0u) ||\n            ((ndsF32BitsSmallInt',
                              'if (((ndsF32BitsSmallInt'))
    wrong = differences(Console(*broken), count=2)
    assert wrong and all(w[1] == 0.0 and w[3] == 'image taken 0 times' for w in wrong)
