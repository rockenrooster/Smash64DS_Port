"""What the entry packet notes for a list is what the N64 would draw it with.

Each effect starts from the battle's state, not from the effect compiled before it; a texture sits where the N64's filter
puts it; and the glow around Kirby's warp star is there. Until 25 December 2026 the knife's opaque mode was noted for the
trail, the wave and the star that are compiled after it, every picture of the packet was half a texel off, and the star had
one bit of alpha."""
import struct
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
for _folder in ('scripts/3d_vfx', 'scripts'):
    sys.path.insert(0, str(ROOT / _folder))
import generate_battle_texture_census as census  # noqa: E402
import generate_nds_entry_effects as gen  # noqa: E402

RENDER_MODE = 0xfffffff8        # othermode L without the alpha compare and the depth source


@pytest.fixture(scope='module')
def kirby():
    resources = {gen.KIRBY_SPECIAL2.file_id: census.load_o2r(ROOT, gen.KIRBY_SPECIAL2)}
    compiler = gen.Compiler(resources[gen.KIRBY_SPECIAL2.file_id], resources)
    compiler.compile_effects(gen.KIRBY_SPECIAL2_EFFECTS, 0)
    return compiler


def commands(compiler, root):
    """The list's own words, with the lists it calls."""
    out, pc = [], root
    while True:
        w0, w1 = struct.unpack_from('>II', compiler.resource.payload, pc)
        out.append((w0, w1))
        if w0 >> 24 == 0xdf:
            return out
        assert w0 >> 24 != 0xde
        pc += 8


def written(compiler, roots):
    """The masks of both mode words, and the colours, that these lists write."""
    masks = {0xe2: 0, 0xe3: 0}
    colours = 0
    for root in roots:
        for w0, _ in commands(compiler, root):
            op = w0 >> 24
            if op in masks:
                bits = (w0 & 0xff) + 1
                masks[op] |= ((1 << bits) - 1) << (32 - (w0 >> 8 & 0xff) - bits)
            colours |= {0xfa: 1, 0xfb: 2}.get(op, 0)
    return masks[0xe3], masks[0xe2], colours


def test_an_effect_writes_only_what_its_own_lists_write(kirby):
    base = 0
    for effect in gen.KIRBY_SPECIAL2_EFFECTS:
        own = written(kirby, effect)
        for group in kirby.groups:
            if base <= group.state.root_index < base + len(effect):
                state = group.state
                noted = (state.othermode_h_mask, state.othermode_l_mask, state.color_write_mask)
                assert all(n & ~o == 0 for n, o in zip(noted, own)), (hex(effect[0]), noted, own)
        base += len(effect)
    # The knife sets an opaque mode; the trail, the wave and the star leave the one their display proc set.
    by_root = {g.state.root_index: g.state for g in kirby.groups}
    assert by_root[0].othermode_l_mask & RENDER_MODE
    assert not any(by_root[i].othermode_l_mask & RENDER_MODE for i in range(1, len(gen.KIRBY_CUTTER_ROOTS)))


def test_the_effects_are_the_roots_in_their_order():
    assert gen.KIRBY_CUTTER_ROOTS == (0x27a0, 0xc70, 0xce0, 0x11b0, 0x1218, 0x1280, 0x2210, 0x2270, 0x22d0, 0x2330, 0x1cf8)


def test_a_texture_is_half_a_texel_on_unless_the_list_asks_for_points(kirby):
    corner = gen.Vertex(0, 0, 0, 0, 0, 0, 0, 0, 0)
    seen = 0
    for group in kirby.groups:
        if group.state.texture_key is not None:
            seen += 1
            assert group.state.texture_filter_offset == 8
            assert gen.Compiler.final_uv(corner, group.state).s == 8 - (group.state.texture_origin_s << 2)
    assert seen == 3        # knife, trail, star; the wave and the fall are plain colours
    compiler = gen.Compiler(kirby.resource, kirby.resources)
    for mask, value, offset in ((0, 0, 8), (0x3000, 0x2000, 8), (0x3000, 0, 0), (0xc000, 0x8000, 8)):
        compiler.othermode_h_mask, compiler.othermode_h = mask, value
        assert compiler.group_state(0).texture_filter_offset == offset


def test_the_star_keeps_its_glow(kirby):
    star = next(t for t in kirby.textures.values() if t.key.fmt == gen.FMT_RGBA)
    assert star.ds_format == gen.TEX_A5I3 and len(star.palette) == 8 and len(star.texels) == 32 * 32
    image = kirby.resource.payload[star.key.image_offset:]
    total = soft = 0
    for y in range(32):
        for x in range(32):
            sx = x if x < 16 else 31 - x                    # sixteen texels, mirrored
            r, g, b, a = image[(y * 16 + sx) * 4:(y * 16 + sx) * 4 + 4]
            texel = star.texels[y * 32 + x]
            colour, alpha = star.palette[texel & 7], (texel >> 3) / 31
            for k, channel in enumerate((r, g, b)):
                total += (channel * a / 255 - (colour >> 5 * k & 31) * 255 / 31 * alpha) ** 2
            soft += 0 < texel >> 3 < 31
    assert (total / (32 * 32 * 3)) ** 0.5 < 3               # of 255; one bit of alpha was 39 off
    assert soft > 32 * 32 // 3


def test_graded_texels():
    assert gen.graded_texels([(255, 0, 0, 255), (0, 0, 255, 128), (9, 9, 9, 0)]) == (bytes(((31 << 3) | 0, (16 << 3) | 1, 0)), (0x001f, 0x7c00, 0, 0, 0, 0, 0, 0))
    assert gen.graded_texels([(1, 2, 3, 0)] * 4) == (bytes(4), (0,) * 8)
