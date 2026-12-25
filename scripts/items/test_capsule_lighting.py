"""The capsule's four runs are lit as the N64 lights them.

Its body, its caps and its emblem are three lists of three objects, and the N64 carries the geometry mode from one to the
next: the third list draws with the lighting that the second switched off, and switches it on behind its triangles. Here
each list starts from the battle's mode, so its setup has to say what stands. Until 25 December 2026 the third did not, and
the red lights of the caps lay on the lower half of the capsule."""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
for _folder in ('scripts/stages', 'scripts'):
    sys.path.insert(0, str(ROOT / _folder))
import generate_nds_native_item_wave1_core as core  # noqa: E402

BATTLE = 0x00220405         # Z, shade, cull back, lighting, smooth
SHOWN = 0x00020000 | 0x00200000 | 0x400
LISTS = ((0x03e0, 0x0440), (0x0540,), (0x05e0,))        # the first branches to its body
SETUPS = (('Header', 'Run0', 'Run1'), ('Second',), ('Third',))


def files():
    return core.sm.load_o2r(core.REPO, core.MODEL_FILE), core.sm.load_o2r(core.REPO, core.ATTR_FILE)


def test_each_run_is_lit_as_the_source_lights_it():
    model, attr = files()
    source, mode = [], BATTLE
    for root in LISTS:
        for part in root:
            pc = part
            while True:
                (w0, w1), = core._words(model, pc, 1)
                pc += 8
                if w0 >> 24 == 0xd9:
                    mode = mode & (w0 | 0xff000000) & 0xffffffff | w1
                elif w0 >> 24 == 0x01:
                    source.append(mode & SHOWN)
                elif w0 >> 24 in (0xde, 0xdf):
                    break
    packet = core._capsule(model, attr)[0]
    ours = []
    for names in SETUPS:
        mode = BATTLE                                   # ndsRendererInitTraversalState, in front of every list
        for name in names:
            body = re.search(r'static void ndsNativeItemCapsule%sSetup\(.*?\n\}' % name, packet, re.S)[0]
            for keep, add in re.findall(r'geometry_mode = \(stats->geometry_mode & 0x(\w+)u\) \| 0x(\w+)u;', body):
                mode = mode & (int(keep, 16) | 0xff000000) & 0xffffffff | int(add, 16)
            if name != 'Header':
                ours.append(mode & SHOWN)
    assert ours == source
    assert [bool(m & 0x20000) for m in source] == [False, True, False, False]
