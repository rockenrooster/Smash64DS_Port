"""The two ways to a sixteen-colour texture. ndsRendererHardwarePackResolvedPal16
against a plain reference: the same palette in the same order, the same nibbles,
and an image with too many colours left as it was, whether the scratch has space
behind the image or not. ndsRendererHardwareFillPal16 against the filler and that
packer one after the other: mirrored, wrapped, odd rows, both byte orders."""
import re
import shutil
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / "src/nds/nds_renderer_texture_convert.c"

MAIN = r"""
enum { ROOM = 4096 };
static u16 image[ROOM], before[ROOM], want[ROOM];
static u32 seed = 1;
static u32 next(u32 n) { seed = seed * 1664525u + 1013904223u; return (seed >> 8) % n; }

static u32 reference(const u16 *in, u32 n, u8 *out, u16 *palette, u32 *clear) {
    u32 count = 0, i, k, swap = 0;
    for (i = 0; i < n; i++) {
        u16 c = (in[i] & 0x8000u) ? in[i] : 0u;
        for (k = 0; k < count && palette[k] != c; k++) { }
        if (k == count) { if (count == 16) return 0; palette[count++] = c; }
    }
    *clear = 0;
    for (k = 0; k < count; k++) if (palette[k] == 0) { palette[k] = palette[0]; palette[0] = 0; *clear = 1; swap = k; break; }
    (void)swap;
    memset(out, 0, (n + 1) / 2);
    for (i = 0; i < n; i++) {
        u16 c = (in[i] & 0x8000u) ? in[i] : 0u;
        for (k = 0; palette[k] != c; k++) { }
        out[i / 2] |= (u8)(k << ((i & 1) * 4));
    }
    return count;
}

int main(void) {
    u32 round, packed = 0, refused = 0, tight = 0, swapped = 0;
    for (round = 0; round < 60000; round++) {
        u32 n = next(20) == 0 ? ROOM - next(900) : 1 + next(700), colours = 1 + next(20), clear = 7, clear_want = 7, i, a, b;
        u16 pick[20], palette[17], palette_want[17];
        for (i = 0; i < colours; i++) pick[i] = (u16)((next(5) == 0 ? 0u : 0x8000u) | next(0x8000));
        for (i = 0; i < n; ) { u16 c = pick[next(colours)]; u32 run = 1 + (next(3) == 0 ? next(9) : 0); while (run-- && i < n) image[i++] = c; }
        for (; i < ROOM; i++) image[i] = (u16)(0xa5a5u ^ i);
        memcpy(before, image, sizeof(image)); memset(palette, 0x5a, sizeof(palette)); memcpy(palette_want, palette, sizeof(palette));
        a = ndsRendererHardwarePackResolvedPal16(image, n, ROOM, palette, &clear);
        b = reference(before, n, (u8 *)want, palette_want, &clear_want);
        assert(a == b);
        assert(palette[16] == 0x5a5a);
        if (a == 0) { refused++; assert(!memcmp(image, before, n * 2)); continue; }
        packed++; tight += n * 2 + (n + 1) / 2 > ROOM * 2; swapped += clear != 0 && ((before[0] & 0x8000u) != 0);
        assert(clear == clear_want && !memcmp(palette, palette_want, a * 2) && !memcmp(image, want, (n + 1) / 2));
    }
    assert(packed > 30000 && refused > 3000 && tight > 300 && swapped > 3000);
    return 0;
}
"""


FILL_MAIN = r"""
enum { ROOM = 128 * 128 };
static u8 texels[4 * ROOM];
static u16 image[ROOM], direct[ROOM];
static u32 seed = 1;
static u32 next(u32 n) { seed = seed * 1664525u + 1013904223u; return (seed >> 8) % n; }
int main(void) {
    u32 round, clears = 0, odd = 0, masked = 0;
    for (round = 0; round < 6000; round++) {
        u16 lut[16], palette[16], palette_want[16];
        NDSRendererTileState tile;
        NDSRendererTexelFill fill;
        u32 i, a, b, clear = 7, clear_want = 7, colours = 1 + next(16), values = 1 + next(16), bytes;
        for (i = 0; i < 16; i++) lut[i] = (i < colours) ? (u16)((next(6) == 0 ? 0u : 0x8000u) | next(0x8000)) : lut[next(colours)];
        for (i = 0; i < sizeof(texels); i++) texels[i] = (u8)(next(values) | next(values) << 4);
        memset(&fill, 0, sizeof(fill)); memset(&tile, 0, sizeof(tile));
        fill.texels = texels; fill.lut = lut; fill.tile = &tile; fill.size = NDS_RENDERER_HW_TEXTURE_SIZ_4B;
        fill.width = 8u << next(5); fill.height = 8u << next(4); fill.upload_width = fill.width;
        fill.materialize_s = next(3) == 0; fill.materialize_t = next(3) == 0; fill.swapped = next(2);
        tile.masks = 2 + next(6); tile.maskt = 2 + next(6); tile.cms = next(4); tile.cmt = next(4);
        fill.source_width = fill.width + next(9); fill.first = next(200);
        if (fill.source_width * fill.height + 200 > sizeof(texels) * 2) continue;
        odd += (fill.source_width & 1) || (fill.first & 1); masked += fill.materialize_s;
        bytes = fill.width * fill.height / 2;
        memset(image, 0xa5, sizeof(image)); memset(direct, 0xa5, sizeof(direct));
        memset(palette, 0x5a, sizeof(palette)); memset(palette_want, 0x5a, sizeof(palette_want));
        ndsRendererHardwareFillTexels(&fill, image);
        a = ndsRendererHardwarePackResolvedPal16(image, fill.width * fill.height, ROOM, palette_want, &clear_want);
        b = ndsRendererHardwareFillPal16(&fill, (u8 *)direct, palette, &clear);
        assert(a != 0 && a == b && clear == clear_want);
        assert(!memcmp(palette, palette_want, a * 2) && !memcmp(direct, image, bytes));
        assert(((u8 *)direct)[bytes] == 0xa5);
        clears += clear;
    }
    assert(clears > 1000 && odd > 1000 && masked > 1000);
    return 0;
}
"""


def functions():
    source = SOURCE.read_text(encoding="utf-8")
    start = source.index("typedef struct NDSRendererPal16Table")
    pack = source[start:source.index("static u32 ndsRendererHardwareTextureLinePixels", start)]
    start = source.index("typedef struct NDSRendererTexelFill")
    fill = source[start:source.index("/* Coverage words to A5I3 bytes", start)]
    scene = (ROOT / "src/nds/nds_renderer_texture_scene.c").read_text(encoding="utf-8")
    masked = re.search(r"^static u32 ndsRendererHardwareTextureMaskedAddress\(.*?^}\n", scene, re.M | re.S).group(0)
    tile = ("typedef struct { u32 cms, cmt, masks, maskt; } NDSRendererTileState;\n"
            "#define NDS_RENDERER_TX_MIRROR 1u\n#define NDS_RENDERER_HW_TEXTURE_MAX_WIDTH 128u\n"
            "#define NDS_RENDERER_HW_TEXTURE_SIZ_4B 0u\n")
    return re.sub(r'target\("arm"\)', "unused", pack), tile + masked + re.sub(r'target\("arm"\)', "unused", fill)


def run_c(tmp_path, body):
    code = tmp_path / "pal16.c"
    code.write_text("#include <assert.h>\n#include <string.h>\ntypedef unsigned char u8; typedef unsigned short u16; typedef unsigned u32;\n"
                    "#define TRUE 1\n#define FALSE 0\n" + body)
    cc = next(c for c in ("gcc", "clang", "cc") if shutil.which(c))
    binary = tmp_path / "pal16.exe"
    built = subprocess.run([cc, "-O2", "-Wall", "-Wextra", "-Werror", str(code), "-o", str(binary)], capture_output=True, text=True)
    assert built.returncode == 0, built.stderr
    run = subprocess.run([str(binary)], capture_output=True, text=True)
    assert run.returncode == 0, run.stdout + run.stderr


def test_pack_equals_the_reference(tmp_path):
    run_c(tmp_path, functions()[0] + MAIN)


def test_the_direct_fill_equals_fill_and_pack(tmp_path):
    pack, fill = functions()
    run_c(tmp_path, pack + fill + FILL_MAIN)
