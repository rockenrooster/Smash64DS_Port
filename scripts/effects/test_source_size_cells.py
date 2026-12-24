"""The healing sparkles at their source's size, in room a base sheet has left (QUAD_SOURCE_SIZE_TEXTURES).

An atlas made up here, with image 7 as the ROM has it: which sheet takes the cells, that they show the image,
and that nothing else in the atlas, its palettes and its table changes."""
import random
import struct
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / 'scripts'), str(ROOT / 'scripts/2d_vfx')]
import generate_nds_particle_banks as gen  # noqa: E402

WIDTH, SIZE = gen.QUAD_ATLAS_WIDTH, gen.QUAD_SHEET_BUDGET_BYTES
GREYS = [(v, v, v) for v in (gen.expand_5bit(n) for n in range(32))]
PURPLE = [(gen.expand_5bit(n), 0, 255) for n in range(32)]
# A sheet's cells and palette: the first has room, but not the colours; the second has too little room for one
# cell, the third for the second one; the last would take them as well as the one before it.
SHEETS = [([(0, 0, 32, 32)], PURPLE), ([(0, 0, 128, 40)], GREYS), ([(0, 0, 96, 64), (96, 40, 32, 24)], GREYS),
          ([(0, 0, 48, 48), (48, 0, 24, 24), (72, 0, 24, 24)], GREYS), ([], GREYS)]


def image():
    payload = gen.load_o2r_blob(ROOT, *gen.TEXTURE_BANK)
    texture = gen.parse_texture_bank(payload)[7]
    return texture, [gen.decode_texture_frame(payload, texture, f) for f in range(texture['frames'])]


def atlas(sheets):
    rng, texels = random.Random(7), bytearray(SIZE * len(sheets))
    rows = [{'texture': 7, 'frame': f, 'sheet': 1, 'x': 8 * f, 'y': 40, 'w': 8, 'h': 8} for f in range(2)]
    rows += [{'texture': 20 + n, 'frame': 0, 'sheet': s, 'x': x, 'y': y, 'w': w, 'h': h}
             for s, (cells, _) in enumerate(sheets) for n, (x, y, w, h) in enumerate(cells, 10 * s)]
    for row in rows:
        for y in range(row['y'], row['y'] + row['h']):
            start = row['sheet'] * SIZE + y * WIDTH + row['x']
            texels[start:start + row['w']] = bytes(rng.randrange(1, 256) for _ in range(row['w']))
    tables = b''.join(struct.pack('<32H', *map(gen.to_bgr555, palette)) for _, palette in sheets)
    return {'admitted': [{'texture': 7, 'width': 8, 'height': 8, 'source_width': 32, 'source_height': 32}],
            'frames': rows, 'payload': bytes(texels) + tables, 'atlas_bytes': len(texels), 'palette_offset': len(texels),
            'sheets': len(sheets), 'base_sheets': len(sheets), 'sheet_bytes': SIZE, 'palette_stride_bytes': 64,
            'palette_sheet_entries': [32] * len(sheets)}


def test_the_first_sheet_with_room_and_the_colours_takes_both_and_nothing_else_changes():
    texture, images = image()
    assert (texture['width'], texture['height'], len(images)) == (32, 32, 2)
    before = atlas(SHEETS)
    after = gen.add_source_size_cells(before, {7: images})
    mine = [row for row in after['frames'] if row['texture'] == 7]
    assert [(r['frame'], r['sheet'], r['w'], r['h']) for r in mine] == [(0, 3, 32, 32), (1, 3, 32, 32)]
    assert after['source_size_cells'] == mine and before == atlas(SHEETS)
    assert [r for r in after['frames'] if r['texture'] != 7] == [r for r in before['frames'] if r['texture'] != 7]
    assert [r['texture'] for r in after['frames']] == [r['texture'] for r in before['frames']]
    taken = {}
    for row, wanted in zip(mine, images):
        at = [3 * SIZE + (row['y'] + y) * WIDTH + row['x'] + x for y in range(32) for x in range(32)]
        shown = gen.decode_ds_frame(bytes(after['payload'][i] for i in at), gen.DS_A3I5, [gen.to_bgr555(c) for c in GREYS], 1024)
        for a, b in zip(shown, wanted):
            assert abs(a[3] - b[3]) <= 255 / 14 + 1
            assert b[3] == 0 or max(abs(p - q) for p, q in zip(a, b[:3])) <= gen.QUAD_SOURCE_SIZE_ERROR
        assert all(before['payload'][i] == 0 for i in at) and not taken.keys() & set(at)
        taken.update(dict.fromkeys(at))
    assert all(a == b or i in taken for i, (a, b) in enumerate(zip(before['payload'], after['payload'])))
    assert len(before['payload']) == len(after['payload'])


def test_no_base_sheet_for_them_stops_the_build():
    _, images = image()
    with pytest.raises(SystemExit):
        gen.add_source_size_cells(atlas(SHEETS[:3]), {7: images})
    late = atlas(SHEETS)
    late['base_sheets'] = 3                              # the sheets behind them come only after the countdown
    with pytest.raises(SystemExit):
        gen.add_source_size_cells(late, {7: images})
