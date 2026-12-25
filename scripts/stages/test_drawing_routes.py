"""The table that knows which routine draws a display list (src/port/renderer_adapter_stage_lanes.c, NDSStageDLRoute).

A list that is not in it takes the long way, some 20 thousand ticks, and so do those that build on it. Until 25 December
2026 each address had two places, and three lists that shared them threw each other out in every frame: a capsule on
Sector Z cost 107 thousand ticks a frame for as long as it lay there, in one build, with ten lists in 64 places. The table
is compiled here as it is and drawn from, a frame at a time."""
import random
import re
import shutil
import subprocess
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
TEXT = (ROOT / 'src/port/renderer_adapter_stage_lanes.c').read_text(encoding='utf-8')
MAIN = r'''
int main(void)
{
    static NDSRelocLoadedFile file = { (void *)1, 1u, 86u };
    char line[16];
    unsigned dl;

    while (fgets(line, sizeof(line), stdin) != NULL)
    {
        if (line[0] == '.')
        {
            gNdsRendererFrame++;
            puts(".");
            continue;
        }
        sscanf(line, "%x", &dl);
        {
            NDSStageDLRoute *route = ndsStageDLRouteSlot((const Gfx *)(uintptr_t)dl);

            if (route->dl == (const Gfx *)(uintptr_t)dl)
            {
                route->frame = gNdsRendererFrame;       /* as ndsRendererAdapterSubmitStageDLFast */
                if (route->root != (dl ^ 0x5a5a5a5au)) { puts("wrong"); }
            }
            else
            {
                puts("long");
                ndsStageDLRouteRecord((const Gfx *)(uintptr_t)dl, &file, dl ^ 0x5a5a5a5au, 1u);
            }
        }
    }
    return 0;
}
'''


def number(name):
    return int(re.search(rf'#define {name} (\d+)u', TEXT).group(1))


PLACES, SHIFT, REACH = number('NDS_SDL_ROUTES'), number('NDS_SDL_ROUTE_SHIFT'), number('NDS_SDL_ROUTE_REACH')


def home(dl):
    return (dl * 2654435761 & 0xffffffff) >> SHIFT


@pytest.fixture(scope='module')
def table(tmp_path_factory):
    folder = tmp_path_factory.mktemp('routes')
    part = TEXT[TEXT.index('typedef struct NDSStageDLRoute\n'):TEXT.index('#include <nds/nds_list_record.h>')]
    head = f'''#include <stdint.h>
#include <stdio.h>
typedef uint32_t u32; typedef uint16_t u16; typedef uint8_t u8;
typedef struct Gfx Gfx;
typedef struct {{ void *data; u32 data_size; u32 asset_id; }} NDSRelocLoadedFile;
#define NDS_DIAG(x) ((void)0)
#define NDS_SDL_ROUTE_NONE 0u
#define NDS_SDL_ROUTES {PLACES}u
#define NDS_SDL_ROUTE_SHIFT {SHIFT}u
#define NDS_SDL_ROUTE_REACH {REACH}u
static u32 gNdsRendererFrame = 1000u;
'''
    (folder / 'routes.c').write_text(head + part.replace(', target("arm")', '') + MAIN, encoding='utf-8')
    cc = shutil.which('gcc') or 'C:/devkitPro/msys2/mingw64/bin/gcc.exe'
    built = subprocess.run([cc, '-std=gnu11', '-w', folder / 'routes.c', '-o', folder / 'routes.exe'], capture_output=True, text=True)
    assert built.returncode == 0, built.stderr[:3000]

    def draw(frames):
        """How many lists of each frame took the long way."""
        ran = subprocess.run([folder / 'routes.exe'], input=''.join(''.join(f'{dl:x}\n' for dl in frame) + '.\n' for frame in frames),
                             capture_output=True, text=True, check=True).stdout
        assert 'wrong' not in ran
        return [frame.count('long') for frame in ran.split('.')[:-1]]
    return draw


def lists(chance, count):
    return [0x02200000 + 8 * at for at in chance.sample(range(0x40000), count)]


def same_home(chance, count):
    first = lists(chance, 1)[0]
    found = [first]
    while len(found) < count:
        dl = lists(chance, 1)[0]
        if home(dl) == home(first) and dl not in found:
            found.append(dl)
    return found


def test_the_shift_fits_the_places():
    assert PLACES == 1 << (32 - SHIFT)


def test_the_lists_of_the_capsule_on_sector_z(table):
    """The addresses of 25 December's build; the last three had one pair of places."""
    seen = [0x022b9240, 0x022b8ca0, 0x022b8e50, 0x022b5d70, 0x022bc990, 0x022b7168, 0x022a75a0, 0x022b5f70, 0x022b5ed0, 0x022b6350, 0x022b71e0]
    assert table([seen] * 50) == [len(seen)] + [0] * 49


def test_lists_of_one_home_keep_their_places(table):
    chance = random.Random(1)
    for _ in range(50):
        assert table([same_home(chance, REACH)] * 20) == [REACH] + [0] * 19


def test_one_too_many_costs_only_itself(table):
    chance = random.Random(2)
    for _ in range(20):
        assert table([same_home(chance, REACH + 1)] * 20) == [REACH + 1] + [1] * 19


def test_a_full_screen_anywhere_in_the_heap(table):
    """Forty lists in every frame, five times what a busy match on Sector Z has; every build puts them somewhere else."""
    chance = random.Random(3)
    for _ in range(400):
        assert table([lists(chance, 40)] * 3) == [40, 0, 0]


def test_what_is_gone_makes_room(table):
    """A long match: thirty at a time, one goes and another comes in every third frame. Each takes the long way once."""
    chance = random.Random(4)
    pool = lists(chance, 1500)
    now, frames, new = pool[:30], [], []
    rest = iter(pool[30:])
    for frame in range(3000):
        come = [next(rest)] if frame % 3 == 0 and frame else []
        if come:
            now = now[1:] + come
        frames.append(chance.sample(now, len(now)))
        new.append(len(come) if frame else len(now))
    assert table(frames) == new


def test_a_list_that_was_out_of_sight_for_a_while(table):
    """Off the screen for twenty frames, with nothing else that wants its place: it is still there."""
    chance = random.Random(5)
    stay, blink = lists(chance, 20), lists(chance, 5)
    assert table([stay + blink] + [stay] * 20 + [stay + blink] * 2) == [25] + [0] * 22
