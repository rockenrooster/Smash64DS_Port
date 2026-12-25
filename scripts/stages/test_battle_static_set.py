"""Dream Land draws from a baked set of textures and uploads nothing in a match,
so the set must hold every picture that the stage shows, and the renderer must
have a slot for every record of it. On 25 December 2026 two pictures of Whispy's
mouth came in and the renderer still had 45 slots for the 47 records: it dropped
the whole set, and the stage drew the slow way, 1.1 million ticks a frame."""
from pathlib import Path
import re
import sys

import pytest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts'))
import _paths  # noqa: E402,F401
import generate_battle_static_textures as baked  # noqa: E402

# Whispy's MObjSubs in file 152: their list, tile and number of pictures.
EYES, MOUTH = (0xF18, 0x0FF8, (32, 32), 2), (0x13D8, 0x16B0, (16, 32), 4)


@pytest.fixture(scope='module')
def records():
    return baked.generate(ROOT).records


def test_the_renderer_has_a_slot_for_every_record(records):
    header = (ROOT / 'include/nds/battle_static_textures.h').read_text(encoding='utf-8')
    renderer = (ROOT / 'src/nds/nds_renderer_preamble.c').read_text(encoding='utf-8')
    slots = re.search(r'^#define NDS_BATTLE_STATIC_TEXTURE_SLOT_COUNT (\d+)u$', header, re.M)
    assert int(slots.group(1)) == len(records)
    # The renderer's own count is that number, not another one beside it.
    assert re.search(r'^#define NDS_RENDERER_HW_TEXTURE_STATIC_COUNT (.*)$', renderer, re.M).group(
        1) == 'NDS_BATTLE_STATIC_TEXTURE_SLOT_COUNT'


def test_a_set_too_large_stops_the_build(records):
    baked.check_slots(ROOT, len(records))
    with pytest.raises(baked.Falsifier, match=r"Dream Land's .* 49 records, 2 more than .* \(47, "):
        baked.check_slots(ROOT, 49)


def test_every_picture_of_whispys_face_is_in_the_set(records):
    actors = baked.census.load_o2r(ROOT, baked.census.O2R_INPUTS['stage_actors'])
    for mobj, site, size, count in (EYES, MOUTH):
        table = actors.pointer_at(mobj + 4)
        for n in range(count):
            image = actors.pointer_at(table.offset + 4 * n).offset
            assert [r for r in records if (r.image.asset_id, r.image.offset) == (actors.file_id, image)
                    and (r.logical_width, r.logical_height) == size and site in r.sites], (hex(mobj), n)
