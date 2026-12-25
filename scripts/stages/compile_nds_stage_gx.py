"""Compile native stage tables to GX programs; no N64 commands at runtime.

All nine VS stages, every 1P-only stage and (scripts/p5/stage_generate.py)
the Remix stages.

FORMAT 11 (2026-12-21): the program is a constant command list. Formats 1-10
gave every run its own matrices, which the CPU rebuilt and copied each frame
(Dream Land's 54 runs, Hyrule Temple's 177). Here a segment (one display
GObj's runs, one DMA) opens with a head that loads the camera once, and
everything after it is written once, when the battle loads the program:

  head     MODE 0, IDENTITY, [painter: TRANS(0, 0, d)], MODE 1,
           LOAD_4x4 camera, [STORE CAMERA_LEVEL]
  binding  RESTORE CAMERA_LEVEL, MULT_4x3 world, [STORE its level]
  run      POLYGON_ATTR, TEXIMAGE_PARAM, PLTT_BASE, BEGIN triangles, corners

* The camera is view x projection, so the projection matrix is identity and
  a corner's clip position is corner x world x camera. A painter (no-Z)
  segment loads it with a zero z column and leaves its depth to the
  projection: TRANS(0, 0, d) there makes z' = w * d, x, y and w untouched,
  and a TRANS(0, 0, -1) before every triangle moves it one painter depth
  nearer (d is the depth before the segment's first triangle). No segment
  mixes the two depth classes.
* A binding's world stands once in the stream. The runtime writes it at the
  load, and again only when its DObj moved. A cross-matrix run's corners
  restore their own bindings' levels.
* Corners are whole source units (after the coordinate rounding their
  triangle always had), divided by the greatest common divisor of their
  binding's coordinates; the world's rows carry 16 x that divisor, so no bit
  of a coordinate is lost and the geometry engine's truncation bites 16
  times lower than under the old unscaled matrices.
* The engine keeps the last colour, texture coordinate and position across
  runs, so a repeated one is not sent again, and a corner takes the one-word
  form (VTX_XY / XZ / YZ, VTX_DIFF) that fits.

The ground actors that draw from packets of their own (ACTORS) are segments
too, after the packet's: one a display GObj, one binding and run a drawable.
They stand where their link has them on the screen; the ground's own right
after its layer, so that they leave in its DMA.

Per frame the CPU writes a segment's camera (16 words), a painter segment's
depth (one) and the worlds that moved.

FORMAT 12 (2026-12-23): the sums of the tables, of each segment's words, of the
patches and of the packet are nds_word_sum's, in place of FNV-1a.
"""
import argparse
import math
import struct
import sys
from pathlib import Path

import generate_nds_native_stage as stage
from nds_word_sum import word_sum, words as words_of

MAGIC = 0x31505847  # GXP1
VERSION = 12
CAMERA_LEVEL = 30       # matrix stack level of the segment's camera
NO_WORD = 0xFFFF
MATRIX_SHIFT = 4        # corners in source units: world rows x 16
SCALE_MAX = 1024        # largest common divisor a binding's corners drop
LOWEST_LEVEL = 24       # a segment's own stack levels: 24-29
G_TEXTURE_GEN = 1 << 18
VS_STAGES = ('castle', 'sector', 'jungle', 'zebes', 'hyrule', 'yoster',
             'dreamland', 'yamabuki', 'inishie')
# P2-6: the 1P campaign's own venues (team stages, Metal, Polygon, Final
# Destination, the Race and both boards per fighter) take the same programs.
BOARD_FIGHTERS = ('mario', 'fox', 'donkey', 'samus', 'luigi', 'link', 'yoshi',
                  'captain', 'kirby', 'pikachu', 'purin', 'ness')
ONE_P_STAGES = (('pupupusmall', 'yostersmall', 'metal', 'zako', 'last', 'bonus3') +
                tuple(f'bonus1_{f}' for f in BOARD_FIGHTERS) +
                tuple(f'bonus2_{f}' for f in BOARD_FIGHTERS))
STAGES = VS_STAGES + ONE_P_STAGES
# Heap ceiling for one stage's resident bytes (battle-lifetime, ndsStageGxLoad).
BODY_MAX = 24576


def body_max(name):
    return BODY_MAX


HEADER = struct.Struct('<4I4H6I')
SEGMENT = struct.Struct('<6HI')
BINDING = struct.Struct('<2H')
PATCH = struct.Struct('<2H')
PATCH_COLOR = 0x8000    # PATCH's dense index: the corner's colour, else its UV
PARAMS = {0: 0, 0x10: 1, 0x13: 1, 0x14: 1, 0x15: 0, 0x16: 16, 0x19: 12, 0x1C: 3,
          0x20: 1, 0x22: 1, 0x23: 2, 0x25: 1, 0x26: 1, 0x27: 1, 0x28: 1,
          0x29: 1, 0x2A: 1, 0x2B: 1, 0x40: 1}
VERTEX_OPS = (0x23, 0x25, 0x26, 0x27, 0x28)


def _cloud_corners():
    import generate_nds_native_yoster_clouds as clouds
    packet = clouds.decode()
    return [packet['dense'][i] for i in packet['corners']]


def _barrel_corners():
    sys.path.insert(1, str(stage._paths.REPO_ROOT / 'scripts/fighters'))
    import generate_nds_native_owners as owners
    packet = owners.decode_tarucann_actor()
    return [packet['dense_vertices'][i] for _, *corners in packet['triangles'] for i in corners]


def _plant_corners():
    import generate_nds_native_inishie_pakkun as plant
    _, vertices = plant.decode()
    return [vertices[i] for triangle in plant.EXPECTED_TRIS for i in triangle]


# Yoshi's Island's three clouds (gryoster.c: three puffs each of one billboard
# list), Congo Jungle's barrel (grjungle.c) and Mushroom Kingdom's two Piranha
# Plants (itpakkun.c, items): their display link, the drawables of each display
# GObj, the source corners (x, y, z, s, t, rgba) all of them share, and the
# origin of their tile (G_SETTILESIZE's uls and ult, 10.2).
ACTORS = {'yoster': (6, (3, 3, 3), _cloud_corners, (0, 0)),
          'jungle': (6, (1,), _barrel_corners, (0, 0)),
          'inishie': (11, (1, 1), _plant_corners, (3, 4))}
ACTOR_FILTER_OFFSET = 16    # their texture coordinates' filter phase, 12.4


def actor_corners(name):
    """An actor drawable's corners as (position, colour, texture coordinate):
    the vertex colour times a white material, and the coordinate from the
    tile's origin under the source's 0xFFFF scale."""
    if name not in ACTORS:
        return []
    _, _, source, origin = ACTORS[name]
    uv = [[(((c * 0xFFFF) >> 17) - (o << 2) + ACTOR_FILTER_OFFSET) & 0xFFFF
           for c, o in zip(v[3:5], origin)] for v in source()]
    return [(tuple(v[:3]), ((v[5] >> 27) & 31) | (((v[5] >> 19) & 31) << 5) | (((v[5] >> 11) & 31) << 10),
             s | (t << 16)) for v, (s, t) in zip(source(), uv)]


def bytes_sum(data):
    return word_sum(words_of(data))


def signature(packet):
    """The packet's counts, vertex rows and corners, as ndsStageGxSourceSum has them."""
    counts = struct.pack('<3I', len(packet.vertices), len(packet.runs), len(packet.corners))
    return word_sum(words_of(counts), words_of(stage._pack_blob_table(packet, 'vertices')),
                    words_of(stage._pack_blob_table(packet, 'corners')))


def run_corners(packet, run):
    """A run's corners as (dense index, binding, position), the position in
    source units after its triangle's coordinate rounding: a triangle that
    does not fit the engine's +/-2047 units is rounded to a multiple of 2, 4
    or 8 units (a range run by its largest corner, a corner of a triangle
    over several bindings by itself)."""
    indices = packet.corners[run.first_corner:run.first_corner + run.triangle_count * 3]
    vertices = [packet.vertices[i] for i in indices]
    shifts = [stage.stage_vertex_coordinate_shift(v) for v in vertices]
    out = []
    for t in range(0, len(indices), 3):
        one_binding = len({v.matrix_binding for v in vertices[t:t + 3]}) == 1
        for k in range(t, t + 3):
            if run.submit_class == stage.SUBMIT_RAW_CURRENT:
                shift = 0
            elif not one_binding:
                shift = shifts[k]
            elif run.submit_class == stage.SUBMIT_PROJECTED_RANGE_OR_MATRIX:
                shift = max(shifts)
            else:
                shift = max(shifts[t:t + 3])
            if shift > MATRIX_SHIFT:
                raise ValueError('Coordinate past the whole-unit range')
            v = vertices[k]
            out.append((indices[k], v.matrix_binding, tuple(
                stage.round_shift_signed(x, shift) << shift for x in (v.x, v.y, v.z))))
    return out


def vertex_colour(policy, rgba, prim=None):
    """Fold the vertex/white cases of the renderer's colour selector.

    Material-dependent colour keeps its live patch. Stage config starts from
    zero (renderer_adapter_stage.c), so fighter flash modulation is absent.
    `prim`: the primitive colour the list itself has set, None if a material
    sets it or nothing has.
    """
    w0, w1 = policy.combine_w0, policy.combine_w1
    first = ((w0 >> 20) & 15, (w1 >> 28) & 15, (w0 >> 15) & 31, (w1 >> 15) & 7)
    second = ((w0 >> 5) & 15, (w1 >> 24) & 15, w0 & 31, (w1 >> 6) & 7)
    shade = 4 in first + second
    lit = bool(policy.geometry_mode & 0x20000) and shade
    painted = first[1] == 15 and first[3] == 7 and (first[0], first[2]) in ((3, 4), (4, 3))
    if painted and (lit or prim is None):
        return None
    if painted:
        # PRIM x SHADE, the corner's own colour: the Great Fox's black and
        # yellow parts, which were plain grey until 2026-12-25.
        rgba = sum((((rgba >> s & 255) * (prim >> s & 255) + 127) // 255) << s for s in (24, 16, 8))
    elif not lit:
        used = first[2:] if policy.othermode_h & (3 << 20) != 1 << 20 else second[2:]
        if policy.othermode_h & (3 << 20) == 1 << 20 and 0 in used:
            used += first[2:]
        if 3 in used or 5 in used:
            return None
    if not (lit or shade or not (w0 or w1)):
        return 0x7FFF
    return ((rgba >> 27) & 31) | (((rgba >> 19) & 31) << 5) | (((rgba >> 11) & 31) << 10)


def vertex_attributes(packet, name='dreamland'):
    """Resolve first-use colour/UV inputs from the native state spans.

    Only explicit texture-on state is baked here. Material-driven UVs and
    implicit-texture cases retain their producer's live prepared values.
    """
    result = {}
    for segment in packet.segments:
        tile, scales, enabled = 0, (0, 0), False
        origins = [(0, 0)] * 8
        prim = None

        def apply(span):
            nonlocal tile, scales, enabled, origins, prim
            for pos in range(span.first_state, span.first_state + span.state_count):
                delta = packet.state_deltas[packet.state_sequence[pos]]
                op = delta.w0 >> 24
                if delta.material_event != stage.INVALID_U8:
                    if op == stage.OP_TEXTURE:
                        enabled = False
                    elif op == stage.OP_SETTILESIZE:
                        origins = [None] * 8
                    elif op == stage.OP_SETPRIMCOLOR:
                        prim = None
                elif op == stage.OP_SETPRIMCOLOR:
                    prim = delta.w1
                elif op == stage.OP_TEXTURE:
                    tile = (delta.w0 >> 8) & 7
                    scales = (delta.w1 >> 16, delta.w1 & 65535)
                    enabled = bool((delta.w0 >> 1) & 127)
                elif op == stage.OP_SETTILESIZE:
                    origins[(delta.w1 >> 24) & 7] = ((delta.w0 >> 12) & 4095, delta.w0 & 4095)

        for binding_index in range(segment.first_binding, segment.first_binding + segment.binding_count):
            binding = packet.bindings[binding_index]
            for index in range(binding.first_run, binding.first_run + binding.run_count):
                run = packet.runs[index]
                apply(packet.state_spans[index])
                policy = packet.policies[run.state_policy]
                epoch = packet.epochs[run.texture_epoch]
                for dense in packet.corners[run.first_corner:run.first_corner + run.triangle_count * 3]:
                    if dense in result:
                        continue
                    v = packet.vertices[dense]
                    uv = None
                    if (enabled and origins[tile] is not None and
                        epoch.material_event == stage.INVALID_U8 and texture_used(policy) and
                        not run.flags & stage.RUN_FLAG_VERTEX_ALPHA_RAMP):
                        offset = (16 if name == 'dreamland' else 8) if policy.othermode_h & (3 << 12) else 0
                        s = ((v.s * scales[0]) >> 17) - origins[tile][0] * 4 + offset
                        t = ((v.t * scales[1]) >> 17) - origins[tile][1] * 4 + offset
                        uv = (s & 65535) | ((t & 65535) << 16)
                    result[dense] = (vertex_colour(policy, v.rgba, prim), uv)
            apply(packet.state_spans[len(packet.runs) + binding_index])
    return result


def texture_used(policy):
    """Texture-on is checked by the caller; mirror the renderer's texel test."""
    w0, w1 = policy.combine_w0, policy.combine_w1
    color = ((w0 >> 20) & 15, (w1 >> 28) & 15, (w0 >> 15) & 31, (w1 >> 15) & 7,
             (w0 >> 5) & 15, (w1 >> 24) & 15, w0 & 31, (w1 >> 6) & 7)
    if 1 in color:
        return True
    first = ((w0 >> 9) & 7, (w1 >> 9) & 7)
    if policy.othermode_h & (3 << 20) != 1 << 20:
        return 1 in first
    second = ((w1 >> 18) & 7, w1 & 7)
    return 1 in second or (0 in second and 1 in first)


def divisors(bindings, corners):
    """Per binding, the greatest common divisor of its corners' coordinates
    (at most SCALE_MAX, so that the world's rows stay in the matrix range)."""
    scale = [0] * bindings
    for rows in corners:
        for binding, position, *_ in rows:
            scale[binding] = math.gcd(scale[binding], *position)
    return [max((d for d in range(1, SCALE_MAX + 1) if s % d == 0), default=1) if s else 1
            for s in scale]


class _Stream:
    """Packed geometry commands: a word of up to four opcodes, then their
    parameters in order."""

    def __init__(self):
        self.words = []
        self.align()

    def align(self):
        self.lane, self.command = 0, 0

    def emit(self, op, *args):
        """Append one command; the index of its first parameter word."""
        if len(args) != PARAMS[op]:
            raise ValueError('Wrong GX parameter count')
        if self.lane == 0:
            self.command = len(self.words)
            self.words.append(0)
        self.words[self.command] |= op << (self.lane * 8)
        self.lane = (self.lane + 1) % 4
        self.words.extend(a & 0xFFFFFFFF for a in args)
        return len(self.words) - len(args)


def vertex_command(position, last):
    """The shortest command that sets the engine's position from `last`."""
    x, y, z = position
    if not all(-32768 <= c <= 32767 for c in position):
        raise ValueError('Vertex does not fit DS VTX16')
    if last is not None:
        if z == last[2]:
            return 0x25, ((x & 0xFFFF) | ((y & 0xFFFF) << 16),)
        if y == last[1]:
            return 0x26, ((x & 0xFFFF) | ((z & 0xFFFF) << 16),)
        if x == last[0]:
            return 0x27, ((y & 0xFFFF) | ((z & 0xFFFF) << 16),)
        delta = [c - l for c, l in zip(position, last)]
        if all(-512 <= d <= 511 for d in delta):
            return 0x28, (sum((d & 0x3FF) << (10 * i) for i, d in enumerate(delta)),)
    return 0x23, ((x & 0xFFFF) | ((y & 0xFFFF) << 16), z & 0xFFFF)


def run_order(packet, segment):
    """A segment's runs in drawing order. A DLLink packet's runs sit in DObj
    preorder and draw head by head, 0 then 2 then 1 then 3
    (syTaskmanUpdateDLBuffers chains the display heads in that order)."""
    ids = range(segment.first_run, segment.first_run + segment.run_count)
    if not packet.binding_heads:
        return list(ids)
    rank = {0: 0, 2: 1, 1: 2, 3: 3}
    return sorted(ids, key=lambda r: rank.get(packet.binding_heads[packet.runs[r].binding_index], 4))


def compile_packet(packet, name='dreamland'):
    if name not in STAGES:
        raise ValueError('Only the native stage venues are admitted')
    if any(run.submit_class not in (stage.SUBMIT_RAW_CURRENT, stage.SUBMIT_PROJECTED_NO_Z,
                                    stage.SUBMIT_PROJECTED_RANGE_OR_MATRIX) for run in packet.runs):
        raise ValueError('Unsupported stage run class')
    attributes = vertex_attributes(packet, name)
    # A corner is (binding, position, colour, texture coordinate), an attribute
    # only the prepared stage knows as (None, its patch).
    corners = [[(binding, position) + tuple((None, dense | bit) if value is None else (value,) for value, bit in
                                            zip(attributes[dense], (PATCH_COLOR, 0)))
                for dense, binding, position in run_corners(packet, run)] for run in packet.runs]
    run_binding = [run.binding_index for run in packet.runs]
    # Presentation order: segments whose GObjs draw one after another are one
    # DMA when their words are neighbours (ndsStageGxCommit).
    segments = [(s.link, i, run_order(packet, s)) for i, s in enumerate(packet.segments)]
    bindings = len(packet.bindings)
    for link, drawables, *_ in filter(None, [ACTORS.get(name)]):
        for count in drawables:
            segments.append((link, len(segments), list(range(len(corners), len(corners) + count))))
            for _ in range(count):
                corners.append([(bindings, position, (colour,), (uv,)) for position, colour, uv in actor_corners(name)])
                run_binding.append(bindings)
                bindings += 1
    actors = len(segments) - len(packet.segments)
    scale = divisors(bindings, corners)
    out, patches = _Stream(), []
    segment_rows = [None] * len(segments)
    binding_rows = [(NO_WORD, s) for s in scale]
    run_rows = [NO_WORD] * len(corners)
    for _, segment_id, order in sorted(segments):
        if not order:  # a layer that draws nothing (Bowser's Stadium's last)
            segment_rows[segment_id] = (len(out.words), 0, NO_WORD, NO_WORD, 0, 0)
            continue
        painter = {r < len(packet.runs) and packet.runs[r].submit_class == stage.SUBMIT_PROJECTED_NO_Z
                   for r in order}
        if len(painter) != 1:
            raise ValueError('A stage segment draws in one depth class')
        painter = painter.pop()
        cross = {r for r in order if len({c[0] for c in corners[r]} | {run_binding[r]}) != 1}
        # A binding a cross run's corner restores, or that comes back later,
        # keeps its matrix at a stack level of its own.
        sequence = [run_binding[r] for r in order]
        again = {b for i, b in enumerate(sequence) if b in sequence[:i] and sequence[i - 1] != b}
        levels = {b: CAMERA_LEVEL - 1 - i for i, b in enumerate(sorted(
            again | {c[0] for r in cross for c in corners[r]}))}
        placed = {c[0] for r in order for c in corners[r]}
        if len(levels) > CAMERA_LEVEL - LOWEST_LEVEL:
            raise ValueError('Too many matrix stack levels')

        out.align()
        first_word = len(out.words)
        out.emit(0x10, 0)
        out.emit(0x15)
        depth_word = out.emit(0x1C, 0, 0, 0) + 2 if painter else NO_WORD
        out.emit(0x10, 1)
        camera_word = out.emit(0x16, *[0] * 16)
        if len(placed) > 1:
            out.emit(0x13, CAMERA_LEVEL)
        mode, current, held, last = 1, None, {}, None

        def set_mode(wanted):
            nonlocal mode
            if mode != wanted:
                out.emit(0x10, wanted)
                mode = wanted

        def place(binding):
            nonlocal current
            if binding_rows[binding][0] != NO_WORD:
                return
            set_mode(1)
            if current is not None:
                out.emit(0x14, CAMERA_LEVEL)
            binding_rows[binding] = (out.emit(0x19, *[0] * 12), scale[binding])
            if binding in levels:
                out.emit(0x13, levels[binding])
            current = binding

        for run_id in order:
            for binding in sorted({c[0] for c in corners[run_id]}):
                place(binding)
            if run_id not in cross and current != run_binding[run_id]:
                set_mode(1)
                out.emit(0x14, levels[run_binding[run_id]])
                current = run_binding[run_id]
            # The material's words are the texture cache's, known when the
            # battle loads the program: one command word, so they are
            # neighbours.
            out.align()
            run_rows[run_id] = out.emit(0x29, 0)
            out.emit(0x2A, 0)
            out.emit(0x2B, 0)
            out.emit(0x40, 0)  # triangles
            for i, (binding, position, *values) in enumerate(corners[run_id]):
                if painter and i % 3 == 0:
                    set_mode(0)
                    out.emit(0x1C, 0, 0, -1)
                if run_id in cross:
                    set_mode(1)
                    if current != binding:
                        out.emit(0x14, levels[binding])
                        current = binding
                for op, value in zip((0x20, 0x22), values):
                    if value[0] is None:
                        patches.append((out.emit(op, 0), value[1]))
                    elif held.get(op) != value:
                        out.emit(op, value[0])
                    held[op] = value
                position = tuple(c // scale[binding] for c in position)
                op, args = vertex_command(position, last)
                out.emit(op, *args)
                last = position
        set_mode(2)
        segment_rows[segment_id] = (first_word, len(out.words) - first_word, camera_word, depth_word,
                                    sum(len(corners[r]) for r in order) // 3, 0)
    words = out.words
    for _ in commands(words):
        pass
    if len(words) > 16384 or len(packet.vertices) >= PATCH_COLOR:
        raise ValueError('GX program exceeds the bounded runtime format')
    word_bytes = struct.pack(f'<{len(words)}I', *words)
    tables = b''.join(SEGMENT.pack(*row, bytes_sum(word_bytes[row[0] * 4:(row[0] + row[1]) * 4]))
                      for row in segment_rows)
    tables += b''.join(BINDING.pack(*row) for row in binding_rows)
    tables += struct.pack(f'<{len(run_rows)}H', *run_rows)
    tables += bytes(-len(tables) % 4)
    if len(tables) + len(word_bytes) > body_max(name):
        raise ValueError('GX program exceeds the stage body heap ceiling')
    patch_bytes = b''.join(PATCH.pack(*row) for row in patches)
    return HEADER.pack(MAGIC, VERSION, stage.blob_gkind(name), signature(packet),
                       len(segment_rows), len(binding_rows), len(run_rows), actors,
                       len(words), len(patches), len(tables), bytes_sum(tables),
                       bytes_sum(patch_bytes), 0) + tables + word_bytes + patch_bytes


def decode(blob):
    """(header, segments, bindings, runs, patches, words), sums checked."""
    header = HEADER.unpack_from(blob)
    magic, version, _, _, ns, nb, nr, _, nw, np, table_bytes, table_sum, patch_sum, _ = header
    if (magic, version) != (MAGIC, VERSION) or len(blob) != HEADER.size + table_bytes + nw * 4 + np * PATCH.size:
        raise ValueError('Invalid GX header/length')
    at = HEADER.size
    tables, words, patches = (blob[at:at + table_bytes], blob[at + table_bytes:at + table_bytes + nw * 4],
                              blob[at + table_bytes + nw * 4:])
    size = ns * SEGMENT.size + nb * BINDING.size + nr * 2
    if table_bytes != size + -size % 4 or bytes_sum(tables) != table_sum or (
            bytes_sum(patches) != patch_sum):
        raise ValueError('Invalid GX tables')
    segments = [SEGMENT.unpack_from(tables, i * SEGMENT.size) for i in range(ns)]
    bindings = [BINDING.unpack_from(tables, ns * SEGMENT.size + i * BINDING.size) for i in range(nb)]
    runs = struct.unpack_from(f'<{nr}H', tables, ns * SEGMENT.size + nb * BINDING.size)
    if any(first + count > nw or bytes_sum(words[first * 4:(first + count) * 4]) != s
           for first, count, _, _, _, _, s in segments):
        raise ValueError('Invalid GX segment words')
    return (header, segments, bindings, runs,
            [PATCH.unpack_from(patches, i * PATCH.size) for i in range(np)], struct.unpack(f'<{nw}I', words))


def commands(words):
    """(opcode, index of its first parameter, parameters) of a packed stream,
    whose every word ends with a command that takes a parameter (GBATEK, GXFIFO:
    "top-most packed command MUST have parameters"; an emulator does not care)."""
    cursor = 0
    while cursor < len(words):
        ops = words[cursor]
        last = ops
        while last > 255:
            last >>= 8
        if PARAMS.get(last, 0) == 0:
            raise ValueError(f'GX word {cursor} ({ops:08x}) ends with a command without a parameter')
        cursor += 1
        for lane in range(4):
            op = (ops >> (8 * lane)) & 255
            if op not in PARAMS or cursor + PARAMS[op] > len(words):
                raise ValueError('Malformed GX command span')
            yield op, cursor, words[cursor:cursor + PARAMS[op]]
            cursor += PARAMS[op]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--stage', choices=STAGES, default='dreamland')
    parser.add_argument('--check', action='store_true')
    args = parser.parse_args()
    packet = stage.generate(stage._paths.REPO_ROOT, args.stage)
    blob = compile_packet(packet, args.stage)
    header = decode(blob)[0]
    if args.check:
        if args.output.read_bytes() != blob:
            raise SystemExit('Stale stage GX program')
    else:
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_bytes(blob)
    triangles = sum(run.triangle_count for run in packet.runs)
    print(f'STAGE_GX_COMPILED stage={args.stage} bytes={len(blob)} words={header[8]} patches={header[9]} triangles={triangles}')


if __name__ == '__main__':
    main()
