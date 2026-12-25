"""Every picture of the entry packet, texel by texel, against the file it comes from.

For each textured group: the texels that its corners' coordinates reach, once as the N64's tile finds them (clamp at the
window, then mask and mirror, then the image as the file has it) and once as the DS finds them in the packet's texture with
the packet's own repeat and flip. Until 25 December 2026 all 16-bit pictures had their texels swapped by pairs (the 7 on the
Blue Falcon had teeth), and a window past 128 texels showed one period of its picture and then the edge (its stripes)."""
import copy
import struct
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
for _folder in ('scripts/3d_vfx', 'scripts'):
    sys.path.insert(0, str(ROOT / _folder))
import generate_nds_entry_effects as gen  # noqa: E402

CLAMP, MIRROR = 2, 1


class Compiled(Exception):
    pass


@pytest.fixture(scope='module')
def packet():
    """All compilers of the packet, and the tile state behind each picture."""
    states, real_convert, real_emit, real_argv = {}, gen.convert_texture, gen.emit, sys.argv

    def convert(state, resources):
        states[gen.texture_key(state)] = (copy.deepcopy(state), resources)
        return real_convert(state, resources)

    def emit(*compilers, **_):
        raise Compiled(compilers)
    gen.convert_texture, gen.emit, sys.argv = convert, emit, ['generate', '--check']
    try:
        gen.main()
    except Compiled as done:
        compilers = done.args[0]
    finally:
        gen.convert_texture, gen.emit, sys.argv = real_convert, real_emit, real_argv
    return compilers, states


def fold(k, mode, mask, window):
    """The N64's tile: a coordinate in the window to a texel of the image."""
    if mode & CLAMP or not mask:
        k = min(max(k, 0), window - 1)
    if mask:
        period, k = k >> mask, k & (1 << mask) - 1
        if mode & MIRROR and period & 1:
            k = (1 << mask) - 1 - k
    return k


def source_texel(state, resources, x, y):
    """The file's texel as (r, g, b, a), 0 to 255."""
    tile = state.tiles[state.texture_tile if state.texture_seen else gen.static.RENDER_TILE]
    load = gen.static.active_load(state, tile)
    data = resources[load.image.asset_id].payload
    bits = 4 << tile.size
    if load.load_kind == gen.static.LOAD_KIND_TILE:
        row = load.image_width * (4 << load.image_size)
        x, y = x + (load.load_uls >> 2), y + (load.load_ult >> 2)
    else:
        row = (2048 + load.load_dxt - 1) // load.load_dxt * 64
    at = load.image.offset * 8 + y * row + x * bits
    raw = int.from_bytes(data[at >> 3:(at >> 3) + 4].ljust(4, b'\0'), 'big')
    value = raw >> 32 - bits - (at & 7) & (1 << bits) - 1
    wide = lambda c: (c << 3 | c >> 2)
    five = lambda v: (wide(v >> 11 & 31), wide(v >> 6 & 31), wide(v >> 1 & 31), (v & 1) * 255)
    if tile.format == gen.FMT_CI:
        entry = value + (tile.palette * 16 if bits == 4 else 0)
        table = resources[state.tlut_image.asset_id].payload
        return five(struct.unpack_from('>H', table, state.tlut_image.offset + entry * 2)[0])
    if tile.format == gen.FMT_RGBA:
        return five(value) if bits == 16 else tuple(value >> s & 255 for s in (24, 16, 8, 0))
    if tile.format == gen.FMT_I:
        return (255, 255, 255, value * 17)                  # the one I picture is a coverage (convert_texture)
    grey, alpha = (value >> 8, value & 255) if bits == 16 else ((value >> 4) * 17, (value & 15) * 17)
    return grey, grey, grey, alpha


def packet_texel(texture, x, y):
    """The DS's texel as (r, g, b, a), 0 to 255."""
    w = texture.key.upload_width
    wide = lambda c, a: tuple((c >> s & 31) * 255 / 31 for s in (0, 5, 10)) + (a,)
    if texture.ds_format == gen.TEX_RGBA:
        c = struct.unpack_from('<H', texture.texels, (y * w + x) * 2)[0]
        return wide(c, 255 if c & 0x8000 else 0)
    if texture.ds_format == gen.TEX_PAL16:
        i = texture.texels[(y * w + x) // 2] >> 4 * (x & 1) & 15
        return wide(texture.palette[i], 255 if texture.palette[i] & 0x8000 else 0)
    v = texture.texels[y * w + x]
    return wide(texture.palette[v & 7], (v >> 3) * 255 / 31) if texture.ds_format == gen.TEX_A5I3 else wide(texture.palette[v & 31], (v >> 5) * 255 / 7)


def reach(k, mode, extent):
    """The DS: the packet's own clamp, or repeat and flip."""
    if mode & CLAMP:
        return min(max(k, 0), extent - 1)
    period, k = divmod(k, extent)
    return extent - 1 - k if mode & MIRROR and period & 1 else k


def test_every_picture_is_the_files(packet):
    compilers, states = packet
    wrong, groups, seen = [], 0, set()
    for compiler in compilers:
        for group in compiler.groups:
            key = group.state.texture_key
            if key is None:
                continue
            groups += 1
            seen.add(key)
            texture = compiler.textures[key]
            state, resources = states[key]
            tile = state.tiles[state.texture_tile if state.texture_seen else gen.static.RENDER_TILE]
            graded = texture.ds_format in (gen.TEX_A5I3, gen.TEX_A3I5)
            off = [v.s for v in group.corners], [v.t for v in group.corners]
            (s0, s1), (t0, t1) = ((min(o) // 16, max(o) // 16) for o in off)
            step = lambda a, b: range(a, b + 1, max(1, (b - a) // 40))
            bad = total = 0
            for t in step(t0, t1):
                for s in step(s0, s1):
                    # Half a texel on is the packet's: texel k of the DS is the one the N64 has its centre on at k.
                    r = source_texel(state, resources, fold(s, tile.cms, tile.masks, tile.width), fold(t, tile.cmt, tile.maskt, tile.height))
                    d = packet_texel(texture, reach(s, key.cms, key.upload_width), reach(t, key.cmt, key.upload_height))
                    total += 1
                    if abs(r[3] - d[3]) > (19 if graded else 0):
                        bad += 1
                    elif r[3] and max(abs(a - b) for a, b in zip(r[:3], d[:3])) * r[3] / 255 > (40 if graded else 9):
                        bad += 1
            if bad > total // 100:
                wrong.append((hex(key.image_asset), hex(key.image_offset), f'{bad} of {total} texels'))
    assert not wrong
    assert groups > 90 and len(seen) > 50


def test_a_window_wider_than_its_picture_repeats():
    assert gen.sampled_mode(CLAMP, 5, 160, 32) == 0
    assert gen.sampled_mode(CLAMP | MIRROR, 5, 160, 32) == MIRROR
    assert gen.sampled_mode(CLAMP, 5, 128, 128) == CLAMP            # the texture holds the window
    assert gen.sampled_mode(CLAMP, 5, 32, 32) == CLAMP
    assert gen.sampled_mode(CLAMP, 0, 48, 48) == CLAMP
    assert gen.sampled_mode(MIRROR, 5, 160, 32) == MIRROR
