"""How long a small shock spark lives (efmanager.c:2330, efManagerVelAddDestroyAnimEnd).

It is the one effect that ends when its material's clock reads 0 or less. Materials step once a picture on the console, by
the ticks the picture stands for (gNdsMObjTickMul), and on a tick without one the clock stood where it began, at 0. So
until 25 December 2026 every spark went on its first update as soon as a picture took two ticks, and nobody saw one. The
console's animation code (battleship_sys_objanim.c with its overlay) runs here in an emulated ARM with the spark's own two
functions: a spark must live as many updates as at 60 pictures a second, whatever the pictures take."""
import pathlib
import random
import shutil
import struct
import sys

import pytest

pytest.importorskip('unicorn')

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / 'scripts/stages'), str(ROOT / 'scripts/menus')]
import test_near_lines as near
from source_test_helpers import function

pytestmark = near.pytestmark
IMPORT = (ROOT / 'src/import/battleship_efmanager.c').read_text(encoding='utf-8')
UPDATE, MAKE = 'efManagerVelAddDestroyAnimEnd', 'efManagerShockSmallMakeEffect'
CONFIG = '#pragma once\n#define NDS_JOINT_RESIDENT 1\n#define NDS_DIAG(x) ((void)0)\n'
HEAD = r'''
#include <ef/effect.h>
#include <sys/objman.h>
#include <sys/objanim.h>
#include <string.h>
extern volatile u32 gNdsMObjTickMul;
volatile u32 gNdsTaskmanHeapGeneration = 1;
static GObj sGObj; static DObj sDObj; static MObj sMObj; static EFStruct sEffect; static AObj sAObjs[32];
static u32 sAObjsUsed, sEnded; static AObjEvent32 *sScript;
void efManagerSetPrevStructAlloc(EFStruct *ep) { (void)ep; }
void gcEjectGObj(GObj *g) { (void)g; sEnded = 1; }
sb32 ndsRelocPointerIsNativeEvent32(const void *p) { (void)p; return TRUE; }
AObj *gcAddAObjForMObj(MObj *mobj, u8 track)
{
    AObj *a = &sAObjs[sAObjsUsed++];
    memset(a, 0, sizeof(*a)); a->track = track; a->next = mobj->aobj; mobj->aobj = a; return a;
}
void gcRemoveAObjFromMObj(MObj *mobj) { mobj->aobj = NULL; mobj->anim_wait = AOBJ_ANIM_NULL; }
'''
DRIVER = r'''
/* The maker: what efManagerMakeEffect does with the material. */
GObj *BASE_MAKE(Vec3f *pos)
{
    (void)pos;
    memset(&sGObj, 0, sizeof(sGObj)); memset(&sDObj, 0, sizeof(sDObj)); memset(&sMObj, 0, sizeof(sMObj));
    sGObj.obj = &sDObj; sGObj.user_data.p = &sEffect; sDObj.parent_gobj = &sGObj; sDObj.parent = DOBJ_PARENT_NULL; sDObj.mobj = &sMObj;
    sDObj.anim_wait = sMObj.anim_wait = AOBJ_ANIM_NULL; sDObj.anim_speed = sMObj.anim_speed = 1.0F;
    sAObjsUsed = sEnded = 0;
    gcAddMObjMatAnimJoint(&sMObj, sScript, 0.0F);
    gcPlayAnimAll(&sGObj);
    return &sGObj;
}
/* `rates`: the materials' rate on each tick, from the one that makes the spark. Its updates until it ends. */
u32 life(AObjEvent32 *script, const u8 *rates, u32 ticks)
{
    Vec3f pos; u32 i;
    sScript = script; gNdsMObjTickMul = rates[0]; efManagerShockSmallMakeEffect(&pos);
    for (i = 1; i < ticks; i++) {
        gNdsMObjTickMul = rates[i]; efManagerVelAddDestroyAnimEnd(&sGObj);
        if (gNdsMObjTickMul != rates[i]) return 0xbad;
        if (sEnded) return i;
    }
    return 0;
}
'''


@pytest.fixture(autouse=True, scope='module')
def quiet_faults():
    import faulthandler
    on = faulthandler.is_enabled()
    faulthandler.disable()
    yield
    if on:
        faulthandler.enable()


def spark_unit():
    """The source's update under the name the port gives it, the maker above, and the port's two around them."""
    update = function((near.DECOMP / 'ef/efmanager.c').read_text(encoding='utf-8'), UPDATE)
    base = {name: 'ndsBaseEF' + name[2:] for name in (UPDATE, MAKE)}
    maker, life = DRIVER.split('/* `rates`')
    return '\n'.join((HEAD, update.replace(UPDATE, base[UPDATE], 1), maker.replace('BASE_MAKE', base[MAKE]),
                      function(IMPORT, UPDATE), function(IMPORT, MAKE), '/* `rates`' + life))


@pytest.fixture(scope='module')
def console(tmp_path_factory):
    folder = tmp_path_factory.mktemp('spark')
    overlay = folder / 'battleship_overlay/src/sys'
    overlay.mkdir(parents=True)
    (folder / 'src/sys').mkdir(parents=True)
    shutil.copy(near.DECOMP / 'sys/objanim.c', folder / 'src/sys/objanim.c')
    near.run('git', '-C', folder, 'apply', '-p1', ROOT / 'scripts/import-overlays/battleship/src_sys_objanim.patch')
    shutil.move(folder / 'src/sys/objanim.c', overlay / 'objanim.c')
    for name, text in {'spark.c': spark_unit(), 'nds_build_config.h': CONFIG, 'nds_scene_harness_config.h': '',
                       'layout.ld': near.LAYOUT}.items():
        (folder / name).write_text(text, encoding='utf-8')
    for source, out in ((folder / 'spark.c', 'spark.o'), (ROOT / 'src/import/battleship_sys_objanim.c', 'objanim.o')):
        near.run(near.GCC + 'gcc', '-std=gnu11', '-O2', '-ffunction-sections', '-fdata-sections', '-march=armv5te', '-mtune=arm946e-s', '-w',
                 '-mthumb', '-mlong-calls', '-Wno-error=int-conversion', '-Wno-error=incompatible-pointer-types', f'-I{folder}', '-D_LANGUAGE_C',
                 '-DSSB64_TARGET_NDS', '-DREGION_US', '-DAVOID_UB', '-DARM9', '-D__NDS__', f'-I{ROOT}/include', f'-I{ROOT}/src',
                 f'-I{near.DECOMP}', f'-I{near.DECOMP}/sys', f'-I{near.DECOMP.parent}', '-IC:/devkitPro/calico/include',
                 '-IC:/devkitPro/libnds/include', '-include', folder / 'nds_build_config.h', '-c', source, '-o', folder / out)
    elf = folder / 'spark.elf'
    # What is not here has the address 0: a call of it (a long one, or it would wrap into the image) stops the emulator.
    near.run(near.GCC + 'gcc', '-march=armv5te', '-mthumb', '-nostartfiles', '-T', folder / 'layout.ld', '-Wl,--gc-sections', '-Wl,-u,life',
             '-Wl,--no-warn-rwx-segments', '-Wl,--unresolved-symbols=ignore-all', folder / 'spark.o', folder / 'objanim.o', '-o', elf,
             '-lm', '-lc', '-lgcc', '--specs=nosys.specs')
    names = {l.split()[2]: int(l.split()[0], 16) for l in near.run(near.GCC + 'nm', elf).splitlines() if len(l.split()) == 3}
    return near.Console(elf.read_bytes(), names)


def life(console, frames, rates):
    """A spark of `frames` frames, its script of the same shape as the game's: a loop, whose turn sets the clock to 0."""
    word = lambda op, flags, payload: struct.pack('<I', op | flags << 7 | payload << 17)
    block = struct.pack('<4f', 0, 0, 1, 1)
    script = word(9, 0x1e, 0) + block + word(10, 1, 0) + struct.pack('<f', 0) + word(9, 0x1e, frames) + block
    for image, wait in enumerate([4] * (frames // 4) + [frames % 4], 1):
        script += word(10, 1, wait) + struct.pack('<f', image)
    script += word(14, 0, 0) + struct.pack('<I', near.CASES)
    console.mu.mem_write(near.CASES, script)
    console.mu.mem_write(near.OUT, bytes(rates))
    return console.call('life', near.CASES, near.OUT, len(rates))


@pytest.mark.parametrize('ticks', (2, 3, 4), ids=lambda n: f'{n} ticks a picture')
def test_a_spark_lives_as_long_at_any_rate(console, ticks):
    steady = [0] * (ticks - 1) + [ticks]
    for frames in (5, 19, 40):
        whole = life(console, frames, [1] * 100)
        assert whole == frames
        for first in range(ticks):
            assert life(console, frames, (steady * 100)[first:first + 100]) == whole


def test_a_spark_lives_as_long_when_the_pictures_vary(console):
    r = random.Random(25)
    for _ in range(100):
        rates = []
        while len(rates) < 100:
            n = r.choice((1, 1, 2, 3))
            rates += [0] * (n - 1) + [n]
        assert life(console, 19, rates[r.randrange(3):][:90]) == 19
