"""A native stage packet's materials as the DS renderer resolves them.

The runtime walks a packet's state spans into its RDP record and asks it, run
by run, for a polygon format, a texture and every corner's colour and
coordinate (ndsRendererNativeStagePrepareRun, nds_renderer_native_owners.c).
This is that walk on the PC, for the stage select's previews
(generate_stage_previews.py): the same rules, one function for each of the
renderer's, named in its comment. A rule the sixteen offered stages never
reach is refused, not guessed.
"""
import struct
from dataclasses import dataclass, field

import generate_nds_native_stage as stage

FMT_RGBA, FMT_CI, FMT_IA, FMT_I = 0, 2, 3, 4
SIZ_4B, SIZ_8B, SIZ_16B, SIZ_32B = range(4)
TX_MIRROR, TX_CLAMP = 1, 2
MAX_EXTENT = 128                # NDS_RENDERER_HW_TEXTURE_MAX_WIDTH
IMPLICIT_SCALE = 0xFFFF
LOAD_BLOCK, LOAD_TILE = 1, 2
CYC_MASK, CYC_2CYCLE = 3 << 20, 1 << 20
TP_PERSP, TF_MASK, TF_BILERP = 1 << 19, 3 << 12, 2 << 12
GEOM_CULL_FRONT, GEOM_CULL_BACK, GEOM_FOG, GEOM_LIGHTING = 0x200, 0x400, 0x10000, 0x20000
C_COMBINED, C_TEXEL0, C_TEXEL1, C_PRIM, C_SHADE, C_ENV = range(6)
C_LOD_FRAC, C_ZERO_AB, C_ZERO_C, C_ZERO_D = 14, 15, 31, 7
A_COMBINED, A_TEXEL0, A_TEXEL1, A_PRIM, A_SHADE, A_ENV, A_ONE, A_ZERO = range(8)
BLEND_NONE, BLEND_PRIM_ALPHA, BLEND_SOURCE_ALPHA, BLEND_PRIM_RGB = range(4)
POLY_ID_MASK = 0x3F
BACKDROP_POLY_ID = 59
# GX words: POLYGON_ATTR and TEXIMAGE_PARAM.
POLY_DECAL, POLY_FOG = 1 << 4, 1 << 15
POLY_CULL_FRONT, POLY_CULL_BACK, POLY_CULL_NONE = 1 << 6, 2 << 6, 3 << 6
TEX_WRAP_S, TEX_WRAP_T, TEX_FLIP_S, TEX_FLIP_T = (1 << b for b in (16, 17, 18, 19))
TEX_TEXCOORD = 1 << 30


class PreviewError(RuntimeError):
    pass


@dataclass
class Tile:
    set_seen: bool = False
    size_seen: bool = False
    format: int = 0
    size: int = 0
    line: int = 0
    tmem: int = 0
    palette: int = 0
    cms: int = 0
    cmt: int = 0
    masks: int = 0
    maskt: int = 0
    uls: int = 0
    ult: int = 0
    lrs: int = 0
    lrt: int = 0
    width: int = 0
    height: int = 0


@dataclass(frozen=True)
class Load:
    image: object
    image_size: int
    image_width: int
    kind: int
    uls: int
    ult: int
    dxt: int
    texels: int
    tmem: int
    valid: bool


@dataclass(frozen=True)
class Image:
    """A texture as uploaded: RGB5A1 texels, or coverage (five bits a texel)
    over an eight-colour ramp."""
    width: int
    height: int
    texels: tuple
    ramp: tuple = ()


@dataclass(frozen=True)
class Run:
    poly: int
    image: Image | None
    params: int                 # TEXIMAGE_PARAM's sampler bits
    corners: tuple              # (colour, (s, t) or None) a dense vertex


class Rdp:
    """The renderer's record of the RDP's state (ndsRendererRecord*,
    nds_renderer_dl_core.c). Images are (asset id, offset)."""

    def __init__(self, geometry, othermode_l=0):
        self.tiles = [Tile() for _ in range(8)]
        self.loads = []
        self.image, self.image_format, self.image_size, self.image_width = None, 0, 0, 0
        self.tlut, self.tlut_count = None, 0
        self.load_texels, self.load_kind = 0, 0
        self.seen = set()
        self.texture_seen = self.texture_on = False
        self.texture_tile = 0
        self.scale = [0, 0]
        self.combine_count, self.w0, self.w1 = 0, 0, 0
        self.othermode_h, self.othermode_l = TP_PERSP | TF_BILERP, othermode_l
        self.geometry = geometry
        self.prim = self.env = self.blend = self.lod_fraction = 0

    # ---- commands
    def set_image(self, w0, image):
        self.seen.add('image')
        self.image_format, self.image_size = (w0 >> 21) & 7, (w0 >> 19) & 3
        self.image_width, self.image = (w0 & 0xFFF) + 1, image

    def set_tile(self, w0, w1):
        self.seen.add('tile')
        t = self.tiles[(w1 >> 24) & 7]
        t.set_seen = True
        t.format, t.size, t.line, t.tmem = (w0 >> 21) & 7, (w0 >> 19) & 3, (w0 >> 9) & 0x1FF, w0 & 0x1FF
        t.palette = (w1 >> 20) & 15
        t.cmt, t.maskt = (w1 >> 18) & 3, (w1 >> 14) & 15
        t.cms, t.masks = (w1 >> 8) & 3, (w1 >> 4) & 15

    def set_tile_size(self, w0, w1):
        self.seen.add('size')
        t = self.tiles[(w1 >> 24) & 7]
        t.size_seen = True
        t.uls, t.ult, t.lrs, t.lrt = (w0 >> 12) & 0xFFF, w0 & 0xFFF, (w1 >> 12) & 0xFFF, w1 & 0xFFF
        t.width = ((t.lrs - t.uls) >> 2) + 1 if t.lrs >= t.uls else 0
        t.height = ((t.lrt - t.ult) >> 2) + 1 if t.lrt >= t.ult else 0

    def load(self, kind, w0, w1):
        self.seen.add('load')
        uls, ult, lrs, last = (w0 >> 12) & 0xFFF, w0 & 0xFFF, (w1 >> 12) & 0xFFF, w1 & 0xFFF
        texels = lrs + 1
        if kind == LOAD_TILE:
            texels = (((lrs - uls) >> 2) + 1) * (((last - ult) >> 2) + 1) if lrs >= uls and last >= ult else 0
        self.load_texels, self.load_kind = texels, kind
        t = self.tiles[(w1 >> 24) & 7]
        kept = texels if texels <= 0xFFFF else 0
        self.loads = self.loads[-1:] + [Load(self.image, self.image_size, self.image_width, kind, uls, ult, last,
                                             kept, t.tmem, self.image is not None and kept != 0 and t.set_seen)]

    def load_at(self, tmem):
        """ndsRendererHardwareFindTextureLoadForTmem."""
        for load in reversed(self.loads):
            if load.valid and load.tmem == tmem:
                return load
        raise PreviewError('a tile with no load of its own')

    def load_tlut(self, w1):
        self.tlut_count = ((w1 >> 14) & 0x3FF) + 1
        if self.image is not None:
            self.tlut = self.image

    def set_texture(self, w0, w1):
        self.texture_seen = True
        self.texture_tile, self.texture_on = (w0 >> 8) & 7, ((w0 >> 1) & 0x7F) != 0
        self.scale = [w1 >> 16, w1 & 0xFFFF]

    def set_combine(self, w0, w1):
        self.combine_count += 1
        self.w0, self.w1 = w0, w1

    def set_prim(self, w0, colour):
        self.prim, self.lod_fraction = colour, w0 & 0xFF

    def apply(self, delta, assets):
        """ndsRendererNativeStageApplyStateSpan, but for a material."""
        op, w0, w1 = delta.w0 >> 24, delta.w0, delta.w1
        if delta.effect == stage.STATE_EFFECT_GEOMETRY:
            self.geometry = (self.geometry & w0) | w1
        elif op == stage.OP_RDPSETOTHERMODE:
            self.othermode_h, self.othermode_l = w0 & 0xFFFFFF, w1
        elif op == stage.OP_SETOTHERMODE_H:
            self.othermode_h = stage.apply_othermode(self.othermode_h, op, w0, w1)
        elif op == stage.OP_SETOTHERMODE_L:
            self.othermode_l = stage.apply_othermode(self.othermode_l, op, w0, w1)
        elif op == stage.OP_SETCOMBINE:
            self.set_combine(w0, w1)
        elif op == stage.OP_TEXTURE:
            self.set_texture(w0, w1)
        elif op == stage.OP_SETTIMG:
            asset = assets[delta.asset_index if delta.asset_index != stage.INVALID_U8 else 0].asset_id
            self.set_image(w0, (asset, w1))
        elif op == stage.OP_SETTILE:
            self.set_tile(w0, w1)
        elif op == stage.OP_SETTILESIZE:
            self.set_tile_size(w0, w1)
        elif op == stage.OP_LOADTLUT:
            self.load_tlut(w1)
        elif op == stage.OP_LOADBLOCK:
            self.load(LOAD_BLOCK, w0, w1)
        elif op == stage.OP_LOADTILE:
            self.load(LOAD_TILE, w0, w1)
        elif op == stage.OP_SETPRIMCOLOR:
            self.set_prim(w0, w1)
        elif op == stage.OP_SETENVCOLOR:
            self.env = w1
        elif op == stage.OP_SETBLENDCOLOR:
            self.blend = w1
        elif op not in (stage.OP_MTX, stage.OP_MOVEWORD, stage.OP_MOVEMEM, stage.OP_SETPRIMDEPTH,
                        stage.OP_SETFOGCOLOR):
            raise PreviewError(f'state opcode {op:#x}')

    # ---- what the combiner reads (nds_renderer_textures_effects.c)
    @property
    def two_cycle(self):
        return (self.othermode_h & CYC_MASK) == CYC_2CYCLE

    def cycle(self, second):
        """((a, b, c, d) of the colour, of the alpha)."""
        w0, w1 = self.w0, self.w1
        if second:
            return (((w0 >> 5) & 15, (w1 >> 24) & 15, w0 & 31, (w1 >> 6) & 7),
                    ((w1 >> 21) & 7, (w1 >> 3) & 7, (w1 >> 18) & 7, w1 & 7))
        return (((w0 >> 20) & 15, (w1 >> 28) & 15, (w0 >> 15) & 31, (w1 >> 15) & 7),
                ((w0 >> 12) & 7, (w1 >> 12) & 7, (w0 >> 9) & 7, (w1 >> 9) & 7))

    def _output_uses(self, which, source, combined):
        """...OutputUsesColor / OutputUsesAlpha: the c and d slots."""
        if not self.combine_count:
            return False
        first = self.cycle(False)[which][2:]
        if not self.two_cycle:
            return source in first
        second = self.cycle(True)[which][2:]
        return source in second or (combined in second and source in first)

    def uses_colour(self, source):
        return self._output_uses(0, source, C_COMBINED)

    def uses_alpha(self, source):
        return self._output_uses(1, source, A_COMBINED)

    def reads_colour(self, source):
        """ndsRendererCombineUsesColor: any slot of either cycle."""
        return source in self.cycle(False)[0] + self.cycle(True)[0]

    def reads_alpha_full(self, source):
        """ndsRendererHardwareOutputReadsAlphaFull."""
        def reads(slots):
            a, b, c, d = slots
            return source in (c, d) or (source in (a, b) and c != A_ZERO)
        if not self.combine_count:
            return False
        first, (a, b, c, d) = self.cycle(False)[1], self.cycle(True)[1]
        if not self.two_cycle:
            return reads(first)
        return reads((a, b, c, d)) or (
            ((A_COMBINED in (a, b) and c != A_ZERO) or d == A_COMBINED) and reads(first))

    @property
    def blender_reads_alpha(self):
        mode = self.othermode_l
        return bool(mode & 0x1000) or (mode & 0xC00) == 0x800 or bool(mode & 0x4000 and not mode & 0x2000)

    @property
    def blend_mode(self):
        """ndsRendererHardwarePrimEnvTexel0BlendMode."""
        if not self.combine_count:
            return BLEND_NONE
        passes = self.cycle(True) in (((C_COMBINED, C_ZERO_AB, C_SHADE, C_ZERO_D),
                                       (A_ZERO, A_ZERO, A_ZERO, A_COMBINED)),
                                      ((C_ZERO_AB, C_ZERO_AB, C_ZERO_C, C_COMBINED),
                                       (A_ZERO, A_ZERO, A_ZERO, A_COMBINED)))
        colour, alpha = self.cycle(self.two_cycle and not passes)
        if colour == (C_PRIM, C_ENV, C_TEXEL0, C_ENV):
            return {(A_TEXEL0, A_ZERO, A_PRIM, A_ZERO): BLEND_PRIM_ALPHA,
                    (A_ZERO, A_ZERO, A_ZERO, A_TEXEL0): BLEND_SOURCE_ALPHA}.get(alpha, BLEND_NONE)
        if (colour, alpha) == ((C_ZERO_AB, C_ZERO_AB, C_ZERO_C, C_PRIM), (A_ZERO, A_ZERO, A_ZERO, A_TEXEL0)):
            return BLEND_PRIM_RGB
        return BLEND_NONE

    @property
    def lerps_texels(self):
        """ndsRendererHardwareUsesTexel01Lerp (water, acid)."""
        if not self.combine_count or not self.two_cycle:
            return False
        first, (colour, alpha) = self.cycle(False), self.cycle(True)
        return (first == ((C_TEXEL1, C_TEXEL0, C_LOD_FRAC, C_TEXEL0), (A_TEXEL1, A_TEXEL0, A_ONE, A_TEXEL0)) and
                colour == (C_COMBINED, C_ZERO_AB, C_SHADE, C_ZERO_D) and
                (alpha[0], alpha[1], alpha[3]) == (A_COMBINED, A_ZERO, A_ZERO) and
                (alpha[2] == A_PRIM or (self.w0 == 0xFC272C04 and alpha[2] == A_SHADE)))

    @property
    def decal(self):
        """ndsRendererHardwareUseDecal: b == d with no texel for a weight."""
        (_, b, c, d), _ = self.cycle(False)
        return bool(self.combine_count) and b == d and c not in (C_TEXEL0, C_TEXEL1)

    @property
    def tile(self):
        return self.tiles[self.texture_tile if self.texture_seen else 0]

    @property
    def implicit_texture(self):
        """ndsRendererHardwareTextureImplicitStateOn."""
        t = self.tile
        return (not self.texture_on and self.seen >= {'image', 'tile', 'size', 'load'} and self.image is not None and
                self.load_texels != 0 and t.set_seen and t.size_seen and 0 not in (t.line, t.width, t.height))

    @property
    def uses_texture(self):
        """ndsRendererHardwareUseTexture."""
        if not self.texture_on and not self.implicit_texture:
            return False
        if not self.combine_count or (self.decal and self.cycle(False)[0][0] == C_PRIM):
            return False
        return self.reads_colour(C_TEXEL0) or self.uses_alpha(A_TEXEL0)

    # ---- colour and alpha
    @property
    def lit_primitive(self):
        """ndsRendererHardwareUsesLitPrimitiveModulate."""
        if not self.combine_count:
            return False
        if self.two_cycle and not (self.env == 0xFFFFFFFF and
                                   self.cycle(True)[0] == (C_COMBINED, C_ZERO_AB, C_ENV, C_ZERO_D)):
            return False
        a, b, c, d = self.cycle(False)[0]
        return b == C_ZERO_AB and d == C_ZERO_D and (a, c) in ((C_PRIM, C_SHADE), (C_SHADE, C_PRIM))

    @property
    def lit_shade(self):
        return bool(self.combine_count) and bool(self.geometry & GEOM_LIGHTING) and self.reads_colour(C_SHADE)

    def colour(self, rgba):
        """ndsRendererHardwarePackedValidVertexColor of the colour source and
        the two choices the run made of it."""
        material = 0
        if self.blend_mode != BLEND_NONE:
            material = 0xFFFFFFFF
        elif self.lit_primitive:
            material = self.prim
        elif self.uses_colour(C_ENV):
            material = self.env
        elif self.uses_colour(C_PRIM):
            material = self.prim
        if not self.combine_count:
            use_material, use_vertex = False, True
        elif self.lit_shade:
            use_material, use_vertex = self.lit_primitive, True
        else:
            use_material = self.uses_colour(C_ENV) or self.uses_colour(C_PRIM)
            use_vertex = not use_material and self.reads_colour(C_SHADE)
        channel = lambda c, shift: (c >> shift) & 0xFF
        out = 0
        for i, shift in enumerate((24, 16, 8)):
            if use_material and use_vertex:
                n = channel(rgba, shift) * channel(material, shift) + 127
                five = (n + 1 + (n >> 8)) >> 11
            elif use_material:
                five = channel(material, shift) >> 3
            elif use_vertex:
                five = channel(rgba, shift) >> 3
            else:
                five = 31
            out |= five << (5 * i)
        return out

    @property
    def opaque_mode(self):
        mode = self.othermode_l
        return (mode & 3) != 1 and not mode & 0x4000 and not mode & 0x1000 and (mode & 0xC00) != 0x800

    @property
    def blends_memory(self):
        """ndsRendererHardwareBlendAlphaUsesMemory."""
        mode = self.othermode_l
        return ((mode >> 18) & 3) == 1 or (self.two_cycle and ((mode >> 16) & 3) == 1)

    def alpha(self, rgba):
        """ndsRendererHardwareAlphaUsesVertex and ndsRendererHardwareAlpha:
        five bits, the first corner's where the vertex decides."""
        if self.opaque_mode or self.blends_memory:
            return 31
        if self.combine_count:
            if self.blend_mode in (BLEND_SOURCE_ALPHA, BLEND_PRIM_RGB):
                return 31
            if self.uses_alpha(A_PRIM):
                return (self.prim & 0xFF) >> 3
            if self.uses_alpha(A_ENV):
                return (self.env & 0xFF) >> 3
            if not self.uses_alpha(A_TEXEL0) and not self.uses_alpha(A_SHADE):
                return 0 if self.uses_alpha(A_ZERO) else 31
        return (rgba & 0xFF) >> 3

    def polygon(self, alpha):
        """ndsRendererHardwarePolyFmt."""
        word = POLY_CULL_NONE | (alpha << 16) | ((self.combine_count & POLY_ID_MASK) << 24)
        if self.decal:
            word |= POLY_DECAL
        if self.geometry & GEOM_FOG:
            word |= POLY_FOG
        if self.geometry & GEOM_CULL_FRONT:
            word &= ~POLY_CULL_BACK
        if self.geometry & GEOM_CULL_BACK:
            word &= ~POLY_CULL_FRONT
        return word


# ---------------------------------------------------------------- textures
def line_pixels(size, line):
    return line * (16 >> size)


def source_bytes(size, texels):
    return (texels + 1) >> 1 if size == SIZ_4B else texels << (size - 1)


def masked_address(coord, mode, mask):
    local = coord & ((1 << mask) - 1)
    return (1 << mask) - 1 - local if mode & TX_MIRROR and (coord >> mask) & 1 else local


def materializes(mode, mask, source, window):
    """ndsRendererHardwareTextureMaterializesMaskedClamp."""
    return (bool(mode & TX_CLAMP) and 0 < mask < 31 and source != 0 and window <= MAX_EXTENT and
            window > 1 << mask <= source <= window)


def needs_wrap(mode, mask, upload, window):
    """ndsRendererHardwareTextureMaskedClampNeedsWrap."""
    if not mode & TX_CLAMP or not 0 < mask < 31 or not upload or not window:
        return False
    if upload != 1 << mask or window <= 1 << mask:
        return False
    return bool(mode & TX_MIRROR) or upload != window


def sampled_extent(mode, mask, window, extent):
    """ndsRendererHardwareTextureSampledExtent."""
    sampled = window if mode & TX_CLAMP else 1 << mask if mask < 31 else 0
    return sampled if 8 <= sampled < extent else extent


def upload_extent(value):
    out = 8
    while out < value and out < MAX_EXTENT:
        out <<= 1
    return out


def rgba16(value, keep):
    """N64 RGBA5551 to the DS's ABGR1555; an unseen colour is zero unless its
    texel will be made opaque."""
    if not value & 1 and not keep:
        return 0
    return (0x8000 if value & 1 else 0) | ((value >> 11) & 31) | (((value >> 6) & 31) << 5) | (((value >> 1) & 31) << 10)


def grey(five):
    return five | (five << 5) | (five << 10)


class Textures:
    """The texel sources: a packet's assets, in their O2R payloads' order."""

    def __init__(self, payloads):
        self.payloads = payloads            # asset id -> big-endian bytes
        self.images = {}

    def byte(self, at, index):
        asset, offset = at
        return self.payloads[asset][offset + index]

    def half(self, at, index):
        asset, offset = at
        return struct.unpack_from('>H', self.payloads[asset], offset + index * 2)[0]

    def nibble(self, at, index):
        value = self.byte(at, index >> 1)
        return value & 15 if index & 1 else value >> 4

    def texel(self, r, image, fmt, size, palette_base, index, keep):
        """ndsRendererHardwareTextureColor."""
        if fmt == FMT_CI:
            entry = palette_base + (self.nibble(image, index) if size == SIZ_4B else self.byte(image, index))
            return rgba16(self.half(r.tlut, entry), keep)
        if fmt == FMT_RGBA and size == SIZ_16B:
            return rgba16(self.half(image, index), keep)
        if fmt == FMT_RGBA:
            colour = (self.half(image, index * 2) << 16) | self.half(image, index * 2 + 1)
            alpha = colour & 0xFF
            return 0 if not alpha and not keep else (0x8000 if alpha else 0) | colour5(colour)
        if fmt == FMT_IA:
            if size == SIZ_4B:
                v = self.nibble(image, index)
                intensity, alpha = ((v >> 1) & 7) * 0x24, v & 1
            elif size == SIZ_8B:
                v = self.byte(image, index)
                intensity, alpha = (v >> 4) * 0x11, v & 15
            else:
                v = self.half(image, index)
                intensity, alpha = v >> 8, v & 0xFF
            return 0 if not alpha and not keep else (0x8000 if alpha else 0) | grey(intensity >> 3)
        if fmt == FMT_I and size in (SIZ_4B, SIZ_8B):
            v = self.nibble(image, index) * 0x11 if size == SIZ_4B else self.byte(image, index)
            return 0x8000 | grey(v >> 3)
        raise PreviewError(f'texel format {fmt} size {size}')

    @staticmethod
    def window(r, t, load, size):
        """What of its load a tile samples, and the texture that takes."""
        width, height = t.width, t.height
        if (0 in (width, height) or max(width, height) > MAX_EXTENT or
                source_bytes(size, width * height) > load.texels * (4 if size == SIZ_32B else 2)):
            width = line_pixels(size, t.line)
            height = (load.texels * 2 * (2 if size == SIZ_4B else 1) // (2 if size >= SIZ_16B else 1)) // width
        source = width, height
        repeat = materializes(t.cms, t.masks, width, t.width), materializes(t.cmt, t.maskt, height, t.height)
        width, height = t.width if repeat[0] else width, t.height if repeat[1] else height
        if not repeat[0] and t.cms & TX_CLAMP and 3 <= t.masks < 31 and t.width > MAX_EXTENT and 1 << t.masks <= source[0]:
            width = 1 << t.masks
        if not repeat[1] and t.cmt & TX_CLAMP and 3 <= t.maskt < 31 and t.height > MAX_EXTENT and 1 << t.maskt <= source[1]:
            height = 1 << t.maskt
        width = sampled_extent(t.cms, t.masks, t.width, width)
        height = sampled_extent(t.cmt, t.maskt, t.height, height)
        origin, stride = (0, 0), source[0]
        if load.kind == LOAD_TILE:
            origin = load.uls >> 2, load.ult >> 2
            stride = load.image_width * 2 if size == SIZ_4B and load.image_size == SIZ_8B else load.image_width
        elif load.dxt:
            stride = line_pixels(size, (2048 + load.dxt - 1) // load.dxt)
        return width, height, source, repeat, origin, stride

    def resolve(self, r, coverage):
        """ndsRendererHardwareResolveOrBindTexture: (the image, the sampler
        bits). `coverage`: the run asked for its I tile's intensity as alpha
        (sNdsRendererHardwareIntensityCoverage)."""
        t = r.tile
        load = r.load_at(t.tmem)
        fmt, size = t.format, t.size
        if fmt == FMT_CI and size not in (SIZ_4B, SIZ_8B):
            size = SIZ_4B if r.tlut_count <= 16 else SIZ_8B
        width, height, source, repeat, origin, stride = self.window(r, t, load, size)
        up_w, up_h = upload_extent(width), upload_extent(height)
        if up_w < width or up_h < height:
            raise PreviewError(f'a {width}x{height} image')
        params = TEX_TEXCOORD if r.othermode_h & TP_PERSP else 0
        for clamp, wraps, wrap, flip in (
                (t.cms, needs_wrap(t.cms, t.masks, up_w, t.width), TEX_WRAP_S, TEX_FLIP_S),
                (t.cmt, needs_wrap(t.cmt, t.maskt, up_h, t.height), TEX_WRAP_T, TEX_FLIP_T)):
            if not clamp & TX_CLAMP or wraps:
                params |= wrap | (flip if clamp & TX_MIRROR else 0)

        pair = None
        if r.lerps_texels:
            other = r.tiles[1]
            second = r.load_at(other.tmem)
            if (fmt, size, other.format, other.size) != (FMT_CI, SIZ_4B) * 2 or up_w != width or up_h != height:
                raise PreviewError('two images of different kinds')
            view = self.window(r, other, second, size)
            if view[:2] != (width, height):
                raise PreviewError('two images of different sizes')
            pair = (second, other.palette, view, tuple(texel_delta(a, b) for a, b in (
                (t.uls, other.uls), (t.ult, other.ult))), (other.cms, other.masks, other.width),
                (other.cmt, other.maskt, other.height), min(r.lod_fraction, 255), (r.w1 >> 18) & 7 == A_SHADE)
        mode = BLEND_NONE if pair else r.blend_mode
        ignores = (pair is None and r.othermode_l & 3 == 0 and not r.uses_alpha(A_TEXEL0) and
                   not r.uses_alpha(A_TEXEL1) and
                   (not r.blender_reads_alpha or
                    not (r.reads_alpha_full(A_TEXEL0) or r.reads_alpha_full(A_TEXEL1))))
        intensity = pair is None and fmt == FMT_I and size in (SIZ_4B, SIZ_8B) and not ignores
        asked = coverage and intensity and mode == BLEND_NONE
        graded = intensity and (mode == BLEND_SOURCE_ALPHA or asked or
                                (coverage and mode == BLEND_PRIM_ALPHA and size == SIZ_8B))
        if intensity and size == SIZ_4B and mode in (BLEND_PRIM_RGB, BLEND_PRIM_ALPHA):
            raise PreviewError('a dedicated coverage texture')
        white = asked and not r.uses_colour(C_TEXEL0)
        key = (load, r.tlut, fmt, size, t.palette, width, height, repeat, origin, stride, t.cms, t.cmt, t.masks,
               t.maskt, ignores, graded, asked, white, mode, (r.prim >> 8, r.env >> 8) if mode else 0, pair)
        image = self.images.get(key)
        if image is None:
            image = self.images[key] = self.convert(
                r, load.image, fmt, size, t, (width, height, up_w, up_h), repeat, origin, stride, ignores,
                graded, asked, white, mode, pair)
        return image, params

    def convert(self, r, image, fmt, size, t, extent, repeat, origin, stride, ignores, graded, asked, white, mode, pair):
        width, height, up_w, up_h = extent
        base = t.palette * 16 if size == SIZ_4B else 0
        texels = [0] * (up_w * up_h)
        for y in range(height):
            sy = masked_address(y, t.cmt, t.maskt) if repeat[1] else y
            for x in range(width):
                sx = masked_address(x, t.cms, t.masks) if repeat[0] else x
                v = self.texel(r, image, fmt, size, base, (origin[1] + sy) * stride + origin[0] + sx,
                               ignores or pair is not None)
                if pair:
                    v = self.blend(r, v, pair, x, y)
                elif graded:
                    v &= 31
                elif mode == BLEND_PRIM_RGB:
                    v = (0x8000 if v & 31 >= 16 else 0) | colour5(r.prim)
                elif mode != BLEND_NONE:
                    v = lerp(v, r.prim, r.env)
                texels[y * up_w + x] = v | 0x8000 if ignores else v
        if width < up_w and t.cms & TX_CLAMP:
            for y in range(height):
                texels[y * up_w + width:(y + 1) * up_w] = [texels[y * up_w + width - 1]] * (up_w - width)
        if height < up_h and t.cmt & TX_CLAMP:
            for y in range(height, up_h):
                texels[y * up_w:(y + 1) * up_w] = texels[(height - 1) * up_w:height * up_w]
        ramp = ()
        if graded:
            steps = [0x8000 | grey((i << 2) + 2) for i in range(8)]
            ramp = tuple(0x7FFF if white else (s if asked else lerp(s, r.prim, r.env)) & 0x7FFF for s in steps)
        return Image(up_w, up_h, tuple(texels), ramp)

    def blend(self, r, first, pair, x, y):
        """ndsRendererHardwareTexel1Color, then ndsRendererHardwareBlendTexel01:
        the second image's texel under this one, mixed in by the primitive's
        LOD fraction, and which of a 4x4 dither the mixed coverage reaches."""
        load, palette, (_, _, source, _, origin, stride), delta, s, t, fraction, second_alpha = pair
        index = ((origin[1] + address(y + delta[1], t[2], source[1], t[0], t[1])) * stride + origin[0] +
                 address(x + delta[0], s[2], source[0], s[0], s[1]))
        second = self.texel(r, load.image, FMT_CI, SIZ_4B, palette * 16, index, True)
        out = 0
        for shift in (0, 5, 10):
            a, b = (((v >> shift) & 31) * 0x21 >> 2 for v in (first, second))
            out |= ((a * (256 - fraction) + b * fraction) >> 11) << shift
        coverage = (first >> 15) * (256 - fraction) + (second >> 15) * fraction
        threshold = (BAYER[(y & 3) * 4 + (x & 3)] << 4) + 8
        return out | (0x8000 if (second >> 15 if second_alpha else coverage > threshold) else 0)


BAYER = (0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5)


def texel_delta(a, b):
    """The first tile's origin past the second's, 10.2 to whole texels."""
    d = ((a - b + 0x800) & 0xFFF) - 0x800
    return -((2 - d) >> 2) if d < 0 else (d + 2) >> 2


def address(coord, window, source, mode, mask):
    """ndsRendererHardwareTextureAddressCoord."""
    if mode & TX_CLAMP:
        coord = max(0, min(coord, window - 1) if window else coord)
    if 0 < mask < 31:
        return min(masked_address(coord, mode, mask), source - 1)
    return min(coord, source - 1) if mode & TX_CLAMP else coord % source


def colour5(rgba):
    return ((rgba >> 27) & 31) | (((rgba >> 19) & 31) << 5) | (((rgba >> 11) & 31) << 10)


def lerp(texel, prim, env):
    """ndsRendererHardwareBlendPrimEnvTexel0."""
    out = texel & 0x8000
    for shift, high in ((0, 27), (5, 19), (10, 11)):
        w = (texel >> shift) & 31
        out |= ((((env >> high) & 31) * (31 - w) + ((prim >> high) & 31) * w + 15) // 31) << shift
    return out


# Yoshi's Island and the zebes beams: a gradient of vertex alpha as a texture
# (ndsRendererNativeStageAlphaRampResolve): white, row r of 32 at alpha r.
ALPHA_RAMP = Image(8, 32, tuple(row for row in range(32) for _ in range(8)), (0x7FFF,) * 8)


def coordinate(coord, scale, origin, offset):
    """ndsRendererHardwareTexCoord, DS 12.4."""
    return ((((coord * scale) >> 17) - (origin << 2) + offset + 0x8000) & 0xFFFF) - 0x8000


def prepare(packet, payloads, materials, owners, linked):
    """Every run's Run, as ndsRendererNativeStagePrepareRun prepares it, None
    where its segment's owner is not of `owners`. `materials`: a material
    event's commands (Material.apply); `linked`: the one stage whose packet
    the ROM links (Dream Land), which keeps another texture phase and has its
    layers' backs culled."""
    textures = Textures(payloads)
    colours = {}
    runs = [None] * len(packet.runs)
    for segment in packet.segments:
        if segment.owner not in owners:
            continue
        geometry = (1 if segment.initial_geometry & 1 else 0) | (GEOM_CULL_BACK if segment.initial_geometry & 2 else 0)
        heads = {0: Rdp(geometry)}
        for b in range(segment.first_binding, segment.first_binding + segment.binding_count):
            binding = packet.bindings[b]
            head = packet.binding_heads[b] if packet.binding_heads else 0
            if head not in heads:
                heads[head] = Rdp(geometry, stage.head_entry_othermode_l(segment.link, head))
            r = heads[head]

            def apply(span):
                for at in range(span.first_state, span.first_state + span.state_count):
                    delta = packet.state_deltas[packet.state_sequence[at]]
                    if delta.effect != stage.STATE_EFFECT_MATERIAL:
                        r.apply(delta, packet.assets)
                    elif delta.material_command == 0:
                        materials[delta.material_event].apply(r)

            for index in range(binding.first_run, binding.first_run + binding.run_count):
                apply(packet.state_spans[index])
                runs[index] = prepare_run(packet, packet.runs[index], r, textures, colours, linked)
            apply(packet.state_spans[len(packet.runs) + b])
    return runs


def prepare_run(packet, run, r, textures, colours, linked):
    policy = packet.policies[run.state_policy]
    if (r.w0, r.w1, r.othermode_h, r.othermode_l, r.geometry) != (
            policy.combine_w0, policy.combine_w1, policy.othermode_h, policy.othermode_l, policy.geometry_mode):
        raise PreviewError('a run whose state is not its policy')
    image, params, scale, origin, offset = None, 0, r.scale, (r.tile.uls, r.tile.ult), 0
    if r.othermode_h & TF_MASK:
        offset = 16 if linked else 8
    if run.flags & stage.RUN_FLAG_VERTEX_ALPHA_RAMP:
        image, params, scale, origin, offset = ALPHA_RAMP, TEX_TEXCOORD, (0x10000, 0x10000), (0, 0), 0
    elif r.uses_texture:
        image, params = textures.resolve(r, bool(run.flags & stage.RUN_FLAG_HEAD_XLU))
        if r.implicit_texture:
            scale = [s or IMPLICIT_SCALE for s in scale]
    corners = packet.corners[run.first_corner:run.first_corner + run.triangle_count * 3]
    for dense in corners:
        # A vertex two runs share keeps what its first run made of it.
        if dense not in colours:
            v = packet.vertices[dense]
            colours[dense] = (r.colour(v.rgba), None if image is None else tuple(
                coordinate(c, s, o, offset) for c, s, o in zip((v.s, v.t), scale, origin)))
    alpha = r.alpha(packet.vertices[corners[0]].rgba)
    poly = r.polygon(alpha)
    if run.flags & stage.RUN_FLAG_CULL_BACK:
        poly = (poly & ~POLY_CULL_NONE) | POLY_CULL_BACK
    painted = run.submit_class == stage.SUBMIT_PROJECTED_NO_Z
    if alpha < 31 and painted:
        poly = (poly & ~(POLY_ID_MASK << 24)) | (BACKDROP_POLY_ID << 24)
    if linked and painted and poly & POLY_CULL_NONE == POLY_CULL_NONE:
        poly = (poly & ~POLY_CULL_NONE) | POLY_CULL_BACK
    return Run(poly, image, params, tuple(colours[d] for d in corners))
