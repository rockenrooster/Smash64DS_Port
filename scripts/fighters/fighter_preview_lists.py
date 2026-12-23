"""A fighter's finished draw list for the character select, root by root.
For generate_fighter_previews.py.

A battle draws a fighter from his generated tables
(generate_nds_native_owners.py): a joint's list is a root, a root is epochs --
a state of the RDP -- and an epoch is runs of corners. The renderer walks them
into a list of geometry commands (ndsFtrLeanMaterialize, whose host twin is
fighter_list_emitter.py) and resolves every texture and shade from the live
materials. This is that walk on the PC with the materials in it, once for each
costume and each picture of the face, so that nothing is left for the DS but a
matrix at the head of a root.

The costumes of a fighter differ in colours alone. So a root's commands are
one list for all of them, in which a texture names a palette and a light's
shade a row, and those are the costume's.
"""
import struct
from dataclasses import dataclass

import fighter_preview_source as source
import _paths  # noqa: F401
import fighter_list_emitter as twin
import generate_nds_native_owners as owners
import p4_native_owner
import stage_preview_material as rdp
import stage_preview_model as model

MTX_MODE, MTX_STORE, MTX_RESTORE, MTX_IDENTITY, MTX_LOAD_4x3 = 0x10, 0x13, 0x14, 0x15, 0x17
COLOR, NORMAL, TEXCOORD, VTX_16, VTX_10 = 0x20, 0x21, 0x22, 0x23, 0x24
POLYGON_ATTR, TEXIMAGE, PLTT, DIF_AMB, BEGIN = 0x29, 0x2A, 0x2B, 0x30, 0x40
MODE_VECTOR, MODE_TEXTURE = 2, 3
NO_SLOT = twin.GX_CURRENT
MOBJ_FLAG_LIGHT1, MOBJ_FLAG_LIGHT2 = 1 << 12, 1 << 13
TRACK_LIGHT1, TRACK_LIGHT2 = 40, 41     # objdef.h nGCAnimTrackLight1Color, ...2Color
WHITE = 0xFFFFFF
# How a corner is written: a 4.12 number of whole model units, of two of them,
# or of sixteenths in two words (NDS_FTR_LEAN_ENTRY_VTX10H, _VTX16).
CORNER_UNIT, CORNER_HALF, CORNER_FINE = 0, 1, 2
TEXGEN_UNIT = 127 * 32767              # NDS_NATIVE_TEXGEN_UNIT, _SCALE_RECIP_Q48
TEXGEN_RECIPROCAL = (1 << 48) // (8 * TEXGEN_UNIT)


class ListError(SystemExit):
    pass


@dataclass(frozen=True)
class Picture:
    """What a TEXIMAGE_PARAM shows: an image (stage_preview_material.Image)
    with its sampler's bits, or a plain colour."""
    image: object
    sampler: int
    shiny: bool = False
    colour: int | None = None


@dataclass(frozen=True)
class Shine:
    """The texture matrix of a reflecting run: its S and T scales and the
    coordinate every corner starts from."""
    scale: tuple
    base: int


class Material(model.Material):
    """An MObj of a fighter: as the source makes it from its MObjSub, its
    costume script played to the costume's frame (lbCommonAddMObjFor-
    FighterPartsDObj), with the light colours a stage's never set."""

    def __init__(self, files, at, script, costume, picture=None):
        super().__init__(files, at, script, float(costume))
        self.light1, self.light2 = files.unpack((at[0], at[1] + 0x60), '2I')
        self.light1 = self.tracks.get(TRACK_LIGHT1, self.light1)
        self.light2 = self.tracks.get(TRACK_LIGHT2, self.light2)
        if picture is not None:     # ftParamSetTexturePartID, over the costume's own
            self.current = picture

    def apply(self, r):
        super().apply(r)
        if self.flags & MOBJ_FLAG_LIGHT1:
            r.light1 = self.light1
        if self.flags & MOBJ_FLAG_LIGHT2:
            r.light2 = self.light2


class View:
    """stage_preview_model.Files over a fighter's."""

    def __init__(self, files):
        self.files = files

    def word(self, at):
        return self.files.u32(*at)

    def unpack(self, at, fmt):
        return struct.unpack_from('>' + fmt, self.files.payload(at[0]), at[1])

    def pointer(self, at):
        return self.files.ptr(*at)

    def entry(self, table, index):
        return None if table is None else self.pointer((table[0], table[1] + index * 4))

    def __getitem__(self, asset):
        return self.files.payload(asset)


class State(rdp.Rdp):
    """The RDP's record as the renderer keeps it for a fighter: the material
    resolver's and the emitter's, given the same commands."""

    def __init__(self, file):
        super().__init__(0)
        self.file = file
        self.stats = twin.Stats()
        self.light1 = self.light2 = 0

    def begin(self):
        """A root's preamble (ftDisplayMainDecideFogDraw, two-cycle)."""
        s = self.stats
        s.geometry_mode = self.geometry = twin.normalize_geometry(0x1 | 0x4 | 0x400 | 0x20000 | 0x200000)
        s.othermode_h = self.othermode_h = (s.othermode_h & ~(3 << 20)) | (1 << 20)
        s.othermode_l = self.othermode_l = 0xC4112078
        self.prim = self.env = 0xFFFFFFFF

    def set_image(self, w0, image):
        super().set_image(w0, image)
        twin.apply_setimage(self.stats, w0, image or 0)

    def set_tile(self, w0, w1):
        super().set_tile(w0, w1)
        twin.apply_settile(self.stats, w0, w1)

    def set_tile_size(self, w0, w1):
        super().set_tile_size(w0, w1)
        twin.apply_settilesize(self.stats, w0, w1)

    def load(self, kind, w0, w1):
        super().load(kind, w0, w1)
        (twin.apply_loadblock if kind == rdp.LOAD_BLOCK else twin.apply_loadtile)(self.stats, w0, w1)

    def set_texture(self, w0, w1):
        super().set_texture(w0, w1)
        twin.apply_texture(self.stats, w0, w1)

    def set_combine(self, w0, w1):
        super().set_combine(w0, w1)
        self.stats.texture_mask |= twin.TEXM_SETCOMBINE
        self.stats.combine_count += 1
        self.stats.combine = (w0, w1)

    def step(self, row):
        """One state delta of the generated tables."""
        w0, w1, effect, foreign = row
        if effect == twin.ST_OTHERMODE:
            twin.apply_othermode(self.stats, w0, w1)
            self.othermode_h, self.othermode_l = self.stats.othermode_h, self.stats.othermode_l
        elif effect == twin.ST_COMBINE:
            self.set_combine(w0, w1)
        elif effect == twin.ST_TEXTURE:
            self.set_texture(w0, w1)
        elif effect == twin.ST_GEOMETRY:
            self.geometry = self.stats.geometry_mode = ((self.stats.geometry_mode & w0) | w1) & 0xFFFFFFFF
        elif effect == twin.ST_IMAGE:
            self.set_image(w0, (foreign - 1 if foreign else self.file, w1))
        elif effect == twin.ST_TILE:
            self.set_tile(w0, w1)
        elif effect == twin.ST_LOAD_TLUT:
            self.load_tlut(w1)
        elif effect == twin.ST_LOAD_BLOCK:
            self.load(rdp.LOAD_BLOCK, w0, w1)
        elif effect == twin.ST_LOAD_TILE:
            self.load(rdp.LOAD_TILE, w0, w1)
        elif effect == twin.ST_TILE_SIZE:
            self.set_tile_size(w0, w1)
        elif effect == twin.ST_PRIM:
            self.set_prim(w0, w1)
        elif effect == twin.ST_BLEND:
            self.blend = w1
        elif effect == twin.ST_LIGHT_COLOR and (w0 >> 16) & 0xFF == twin.MW_LIGHTCOL:
            if w0 & 0xFFFF in (0x00, 0x04):
                self.light1 = w1
            elif w0 & 0xFFFF in (0x18, 0x1C):
                self.light2 = w1


def times(light, material):
    """An eight-bit light's channel by a material's, in five bits."""
    n = light * material + 127
    return (n + 1 + (n >> 8)) >> 11


def shade_word(light1, light2, material):
    """DIFFUSE_AMBIENT of an epoch (ndsRendererResolveEpochShade): each light
    by the material's colour, None for none. Where the two together would pass
    the colour itself the diffuse gives way."""
    def colour(light):
        return [times(light >> s & 0xFF, material >> s & 0xFF) if material is not None else light >> s >> 3 & 31
                for s in (24, 16, 8)]
    diffuse, ambient = colour(light1), colour(light2)
    if material is not None and material >> 8 != WHITE:
        diffuse = [min(d, max(0, full - a)) for d, a, full in zip(diffuse, ambient, colour(0xFFFFFFFF))]
    return sum(d << 5 * i | a << (16 + 5 * i) for i, (d, a) in enumerate(zip(diffuse, ambient)))


class Tables:
    """The generated tables of the detail a fighter is drawn in: root offset
    -> (tables, row, light preamble, matrix slot)."""

    def __init__(self, repo, fighter, generated=None):
        name = fighter.name
        self.roots = {}
        if fighter.kind in (source.MARIO, source.FOX):
            t = owners.build_mariofox_runtime_context(repo, 'high')
            both = t['source_context']
            t['light_preambles'] = both['light_preambles']
            rows, lights = dict(both['owner_roots'])[name], both['owner_light_preamble_indices'][name]
            bindings, slots = both['owner_root_bindings'][fighter.kind], t['owner_cross_slots'][fighter.kind]
            if 'dense_normals' not in t:
                t['dense_normals'] = owners._build_dense_shade_words(
                    t['dense_vertices'], t['runs'], t['run_first_unique'], t['run_unique_count'], t['run_unique_dense'],
                    t.get('run_metadata') or [0] * len(t['runs']))
            for row, light, binding in zip(rows, lights, bindings):
                self.add(t, row, light, slots[binding])
            self.alias = {}
            return
        if fighter.export is not None and name not in p4_native_owner.DONORS:
            donor = p4_native_owner.load_donor(name, fighter.export.parent)
            p4_native_owner.register(name, generated / name / 'o2r', donor['attributes'], p4_native_owner.load_pins(name))
        t = owners.build_owner_runtime_context(repo, name, ('high', 'low')[fighter.detail])
        slots = t['topology'][3]
        for i, row in enumerate(t['roots']):
            self.add(t, row, t['light_preamble_indices'][i], slots[i] if i < len(slots) else NO_SLOT)
        for program in owners.build_owner_root_programs(repo, t) if name in owners.OWNER_ROOT_PROGRAMS else ():
            seen = program.get('verification_contexts') or [t] * len(program['roots'])
            for i, row in enumerate(program['roots']):
                own = seen[i] if 'direct_epoch_policies' in seen[i] else t
                self.add(own, row, program['light_indices'][i], program['cross_slots'][i])
        self.alias = {drawn: table for table, drawn in (t.get('runtime_root_aliases') or {}).items()}

    def add(self, tables, row, light, slot):
        """One a root: of a list two programs share, the one that keeps its
        joint's matrix for another's corners."""
        kept = self.roots.get(row[0])
        if kept is None or (kept[3] == NO_SLOT and slot != NO_SLOT):
            self.roots[row[0]] = (tables, row, light, slot)

    def of(self, offset):
        return self.roots.get(offset) or self.roots.get(self.alias.get(offset))


class Emitter:
    """The commands of a sequence of roots, each as its own list of (opcode,
    parameters): final words, or a Picture (TEXIMAGE), a Shine (the texture
    matrix and the coordinate under it) or 'world' (the joint's matrix)."""

    def __init__(self, files, file, corner):
        self.textures = rdp.Textures(View(files))
        self.state = State(file)
        self.corner = corner

    def position(self, corner):
        x, y, z = corner[:3]
        if self.corner == CORNER_FINE:
            xy, zw = owners.pack_fifo_vertex16_scaled(x, y, z, 'corner')
            return VTX_16, (xy, zw)
        x, y, z = (units(c, self.corner) for c in (x, y, z))
        return VTX_10, ((x & 0x3FF) | (y & 0x3FF) << 10 | (z & 0x3FF) << 20,)

    def root(self, entry, materials):
        tables, row, light, slot = entry
        r, s, out = self.state, self.state.stats, []
        epochs, runs, deltas, order = (tables[k] for k in ('epochs', 'runs', 'state', 'sequence'))
        group_first, group_count, group_type, corner_first, corner_count, corners = tables['primitive_streams'][2]
        flags = tables.get('run_metadata') or [0] * len(runs)
        normals, dense, positions = tables['dense_normals'], tables['dense_vertices'], tables['gx_positions']

        def span(first, count):
            for k in range(count if first != twin.STATE_NONE else 0):
                r.step(deltas[order[first + k]])

        r.begin()
        out.append((MTX_LOAD_4x3, 'world'))
        if slot != NO_SLOT:
            out.append((MTX_STORE, (slot,)))
        if light:
            r.light1, r.light2 = tables['light_preambles'][light]
        prepared = shiny = False
        coordinates = picture = None
        for e in range(row[1], row[1] + row[4]):
            before, after, _, first_run, befores, afters, _, _, actions, run_count, material_slot, _ = epochs[e]
            span(before, befores)
            if material_slot not in (twin.MATERIAL_NONE,) and material_slot < len(materials):
                materials[material_slot].apply(r)
            span(after, afters)
            if befores or afters or material_slot != twin.MATERIAL_NONE:
                prepared = False
            policy = tables['direct_epoch_policies'][e]
            textured, coloured = twin.POLICY_TEXTURED[policy & 7], twin.POLICY_USE_MATERIAL[policy & 7]
            # A colour without a texture is a texture of that colour: the DS
            # lights a vertex before it is clamped, the source after.
            plain = r.prim >> 8 if coloured and not textured else None
            if actions and s.geometry_mode & twin.GEOM_LIGHTING:
                out.append((DIF_AMB, (shade_word(r.light1, r.light2, r.prim if coloured and textured else None),)))
            for n in range(first_run, first_run + run_count):
                unlit = bool(flags[n] & twin.RUN_UNLIT)
                alpha = (flags[n] & twin.RUN_ALPHA_MASK) >> twin.RUN_ALPHA_SHIFT if unlit else 31
                if not prepared and textured:
                    coordinates = twin.texture_params(s)
                    picture = self.textures.resolve(r, False)
                prepared = True
                turning = bool(s.geometry_mode & twin.GEOM_TEXTURE_GEN) and bool(textured)
                if turning and (unlit or s.geometry_mode & 0x80000):
                    raise ListError('a reflection the engine cannot turn')
                if shiny:
                    out += [(MTX_MODE, (MODE_TEXTURE,)), (MTX_IDENTITY, ()), (MTX_MODE, (MODE_VECTOR,))]
                if textured:
                    out.append((TEXIMAGE, Picture(picture[0], picture[1] & ~rdp.TEX_TEXCOORD, turning)))
                elif plain is not None:
                    out.append((TEXIMAGE, Picture(None, 0, colour=plain)))
                else:
                    out.append((TEXIMAGE, (0,)))
                if turning:
                    shine = Shine(coordinates[:2], shine_base(coordinates))
                    out += [(MTX_MODE, (MODE_TEXTURE,)), (MTX_LOAD_4x3, shine), (MTX_MODE, (MODE_VECTOR,)),
                            (TEXCOORD, (shine.base,))]
                shiny = turning
                cull = twin.POLY_CULL_NONE if policy & twin.POLICY_CULL_NONE else twin.POLY_CULL_BACK
                out.append((POLYGON_ATTR, (cull | alpha << 16 | (not unlit) | (s.combine_count & 63) << 24,)))
                out.append((BEGIN, (0,)))
                if plain is not None:
                    out.append((TEXCOORD, (0x00400040,)))

                def corner(d):
                    out.append((COLOR if unlit else NORMAL, (normals[d],)))
                    if textured and not turning:
                        out.append((TEXCOORD, (twin.uv_word(dense[d], coordinates),)))
                    out.append(self.position(positions[d]))

                g = group_first[n]
                if runs[n][2] & twin.RUN_CLASS_MASK == twin.RUN_CROSS:
                    active = slot
                    for packed in corners[corner_first[g]:corner_first[g] + runs[n][1] * 3]:
                        other = packed >> twin.CORNER_MATRIX_SHIFT
                        other = slot if other == twin.GX_CURRENT else other
                        if other != active:
                            out.append((MTX_RESTORE, (other,)))
                            active = other
                        corner(packed & twin.DENSE_ID_MASK)
                    if active != slot:
                        out.append((MTX_RESTORE, (slot,)))
                else:
                    for i in range(g, g + group_count[n]):
                        if group_type[i] or (i > g and group_type[i - 1]):
                            out.append((BEGIN, (group_type[i],)))
                        for d in corners[corner_first[i]:corner_first[i] + corner_count[i]]:
                            corner(d)
        span(row[2], row[5])
        if shiny:
            out += [(MTX_MODE, (MODE_TEXTURE,)), (MTX_IDENTITY, ()), (MTX_MODE, (MODE_VECTOR,))]
        return out


def units(sixteenths, corner):
    """A model coordinate in whole units, or in halves of them rounded up."""
    if sixteenths & 15:
        raise ListError('a corner off the unit grid')
    whole = sixteenths >> 4
    return whole if corner == CORNER_UNIT else (whole + 1) >> 1


def shine_base(coordinates):
    """The coordinate where the source's sphere map has its middle, which a
    normal across both axes gets (ndsFighterPacketTexgenBaseWord)."""
    out = 0
    for i, (scale, origin) in enumerate(zip(coordinates[:2], coordinates[2:4])):
        factor = ((scale & 0xFFFF) * TEXGEN_RECIPROCAL) >> 8
        out |= ((((TEXGEN_UNIT * factor) >> 40) + coordinates[4] - (origin << 2)) & 0xFFFF) << 16 * i
    return out


# ---------------------------------------------------------------- one list for all costumes
@dataclass(frozen=True)
class Shown:
    """A TEXIMAGE of a root as every costume has it: `own` its pictures by
    costume, `faces` {texture part's id: the same} where a script swaps it."""
    own: tuple
    part: int | None = None
    faces: tuple = ()           # ((id, pictures), ...)


@dataclass(frozen=True)
class Shade:
    """A DIF_AMB by costume."""
    words: tuple


def fold(lists, swapped):
    """A root's commands for all costumes. `lists`: a list per costume, the
    face as each costume has it. `swapped`: {(part, id): lists} with one
    texture part showing that picture."""
    out = []
    shapes = {tuple(op for op, _ in commands) for commands in lists + [c for cs in swapped.values() for c in cs]}
    if len(shapes) != 1:
        raise ListError('costumes of different shapes')
    for i, (op, value) in enumerate(lists[0]):
        values = tuple(commands[i][1] for commands in lists)
        faces = {key: tuple(commands[i][1] for commands in c) for key, c in swapped.items()}
        faces = {key: v for key, v in faces.items() if v != values}
        if op == TEXIMAGE and any(isinstance(v, Picture) for v in values):
            if len({(v.sampler, v.shiny) for v in values}) != 1:
                raise ListError('a texture sampled in two ways')
            parts = {part for part, _ in faces}
            if len(parts) > 1:
                raise ListError('two texture parts on one material')
            part = parts.pop() if parts else None
            out.append((op, Shown(values, part, tuple(sorted(
                (key[1], tuple(commands[i][1] for commands in c)) for key, c in swapped.items() if key[0] == part)))))
        elif faces or (op != DIF_AMB and len(set(values)) != 1):
            raise ListError(f'command {op:#x} differs between costumes')
        else:
            out.append((op, Shade(tuple(v[0] for v in values)) if op == DIF_AMB else value))
    return out


def shorten(commands):
    """The same drawing in fewer words: what the engine already holds is not
    sent again. It computes a corner's colour when its normal comes, from the
    matrix, the lights and the shade it then has."""
    out, held = [], {}
    pending = None              # a polygon's attributes, sent with the next BEGIN that needs them
    for op, value in commands:
        if op == TEXIMAGE:
            if held.get(TEXIMAGE) != value:
                out.append((op, value))
                held[TEXIMAGE] = value
                held.pop(TEXCOORD, None)
                held.pop(BEGIN, None)
        elif op == DIF_AMB:
            if held.get(op) != value:
                out.append((op, value))
                held[op] = value
                held.pop('colour', None)
        elif op == POLYGON_ATTR:
            pending = value
        elif op == BEGIN:
            if pending is not None and pending != held.get(POLYGON_ATTR):
                out.append((POLYGON_ATTR, pending))
                held[POLYGON_ATTR] = pending
                held.pop(BEGIN, None)
                held.pop('colour', None)
            pending = None
            # Loose triangles run on; a strip ends with its BEGIN.
            if held.get(BEGIN) != value or value != (0,):
                out.append((op, value))
                held[BEGIN] = value
        elif op in (COLOR, NORMAL):
            if held.get('colour') != (op, value):
                out.append((op, value))
                held['colour'] = (op, value)
        elif op == TEXCOORD:
            if held.get(op) != value:
                out.append((op, value))
                held[op] = value
        elif op == MTX_IDENTITY:
            # The end of a reflection: no other texture here reads that matrix.
            # The game's do: the runtime puts one behind the last root.
            while out[-1][0] == MTX_MODE:
                out.pop()
            held['identity'] = True
        elif op == MTX_MODE and held.pop('identity', False):
            pass
        else:
            if op in (MTX_LOAD_4x3, MTX_RESTORE):
                held.pop('colour', None)
            out.append((op, value))
    return out


def triangles(commands):
    """What the engine makes of a list: every triangle in order, each corner
    with all it depends on."""
    out, corners = [], []
    matrix, shade, texture, coordinate, attributes, colour, kind, shine, mode = None, None, None, None, None, None, 0, None, 2
    pending = None
    for op, value in commands:
        if op == MTX_LOAD_4x3 and isinstance(value, Shine):
            shine = value
        elif op == MTX_LOAD_4x3:
            matrix = value
        elif op == MTX_RESTORE:
            matrix = value
        elif op == MTX_MODE:
            mode = value
        elif op == DIF_AMB:
            shade = value
        elif op == TEXIMAGE:
            texture = value
        elif op == POLYGON_ATTR:
            pending = value
        elif op == BEGIN:
            if pending is not None:
                attributes, pending = pending, None
            kind, corners = value[0], []
        elif op == NORMAL:
            colour = (value, matrix, shade, attributes)
        elif op == COLOR:
            colour = value
        elif op == TEXCOORD:
            coordinate = value
        elif op in (VTX_16, VTX_10):
            shiny = isinstance(texture, Shown) and texture.own[0].shiny
            corners.append((value, matrix, colour, texture, coordinate if texture != (0,) else None,
                            (shine, colour[0]) if shiny else None, attributes))
            n = len(corners)
            if kind == 0 and n % 3 == 0:
                out.append(tuple(corners[-3:]))
            elif kind == 2 and n >= 3:
                out.append(tuple(corners[-3:]) + (n & 1,))
            elif kind == 3 and n >= 4 and n % 2 == 0:
                out.append(tuple(corners[-4:]))
            elif kind == 1 and n % 4 == 0:
                out.append(tuple(corners[-4:]))
    return out


# ---------------------------------------------------------------- a fighter
@dataclass
class Root:
    """One thing a joint can draw: `part` None for its own list, a number for
    an alternate part, 'access' for the costume accessory. Its commands, none
    for a list without geometry."""
    joint: int
    part: object
    commands: list


def corner_of(tables, entries):
    """The coarsest corner all of a fighter's geometry fits exactly, else the
    halved one the battle's lists take (ndsFtrLeanModelIsWide)."""
    reach = 0
    for t, row, _, _ in entries:
        for run in range_of_runs(t, row):
            for d in corners_of_run(t, run):
                p = t['gx_positions'][d][:3]
                if any(c & 15 for c in p):
                    return CORNER_FINE
                reach = max(reach, *(c >> 4 if c >= 0 else -(c >> 4) - 1 for c in p))
    return CORNER_UNIT if reach <= 511 else CORNER_HALF if reach <= 1022 else CORNER_FINE


def range_of_runs(tables, row):
    for e in range(row[1], row[1] + row[4]):
        yield from range(tables['epochs'][e][3], tables['epochs'][e][3] + tables['epochs'][e][9])


def corners_of_run(tables, run):
    first, count, _, corner_first, corner_count, corners = tables['primitive_streams'][2]
    if tables['runs'][run][2] & twin.RUN_CLASS_MASK == twin.RUN_CROSS:
        at = corner_first[first[run]]
        return [c & twin.DENSE_ID_MASK for c in corners[at:at + tables['runs'][run][1] * 3]]
    return [c & twin.DENSE_ID_MASK for g in range(first[run], first[run] + count[run])
            for c in corners[corner_first[g]:corner_first[g] + corner_count[g]]]


def without_id(commands):
    """A polygon's id counts the combine modes set before it, other roots'
    with them: it may differ where nothing else does."""
    return [(op, (v[0] & 0xFFFFFF,)) if op == POLYGON_ATTR else (op, v) for op, v in commands]


def roots(repo, fighter, generated=None):
    """(corner form, [Root]) of all a fighter shows on the select, in drawing
    order, a joint's alternate parts behind its first."""
    tables = Tables(repo, fighter, generated)
    draws, entries = fighter.draws(), {}
    slots = {}
    for joint, part, row in draws:
        entry = tables.of(row[0][1])
        if entry is None and not empty_list(fighter, row[0]):
            raise ListError(f'{fighter.name}: joint {joint} part {part} at {row[0][1]:#x} is in no table')
        entries[joint, part] = entry
        if entry and entry[3] != NO_SLOT and part != 'access':
            if slots.setdefault(joint, entry[3]) != entry[3]:
                raise ListError(f'{fighter.name}: joint {joint} has two matrix slots')
    # Whatever part a joint wears, others' corners may hang from its matrix.
    for (joint, part), entry in entries.items():
        if entry and joint in slots and part != 'access':
            entries[joint, part] = (*entry[:3], slots[joint])
    corner = corner_of(tables, [e for e in entries.values() if e])
    faces, ids = fighter.texture_parts(), fighter.texture_ids()
    view = View(fighter.files)
    shared = rdp.Textures(view)
    first = []
    for joint, part, row in draws:
        if not any(j == joint and (p == 'access') == (part == 'access') for j, p, _ in first):
            first.append((joint, part, row))

    def emit(sequence, costume, shown):
        """The sequence's commands, a list a root; `shown`: (texture part, id)
        or None."""
        emitter = Emitter(fighter.files, fighter.model, corner)
        emitter.textures = shared
        out = []
        for joint, part, row in sequence:
            if entries[joint, part] is None:
                out.append([])
                continue
            materials = []
            for i, at in enumerate(row[1]):
                picture = shown[1] if shown and part != 'access' and faces[shown[0]] == (joint, i) else None
                materials.append(Material(view, at, row[2][i] if i < len(row[2]) else None, costume, picture))
            out.append(emitter.root(entries[joint, part], materials))
        return out

    looks = [None] + [(p, i) for p in range(len(faces)) for i in ids[p]]
    out = []
    base = {look: [emit(first, c, look) for c in fighter.costumes] for look in looks}
    for joint, part, row in draws:
        if (joint, part, row) in first:
            at, seen = first.index((joint, part, row)), base
        else:
            at = next(i for i, (j, p, _) in enumerate(first) if j == joint and p != 'access')
            swapped = first[:at] + [(joint, part, row)] + first[at + 1:]
            seen = {look: [emit(swapped, c, look) for c in fighter.costumes] for look in looks}
            for look in looks:
                for new, old in zip(seen[look], base[look]):
                    if any(without_id(a) != without_id(b) for i, (a, b) in enumerate(zip(new, old)) if i != at):
                        raise ListError(f'{fighter.name}: part {part} of joint {joint} changes another joint')
        commands = fold([c[at] for c in seen[None]], {look: [c[at] for c in seen[look]] for look in looks if look}) \
            if entries[joint, part] else []
        short = shorten(commands)
        if triangles(short) != triangles(commands):
            raise ListError(f'{fighter.name}: joint {joint} part {part} draws something else when shortened')
        out.append(Root(joint, part, short))
    return corner, out


def empty_list(fighter, at):
    """A list that is only G_ENDDL, or sets state and draws nothing (Remix
    models have some; ndsFighterDisplayContractSelectDL)."""
    data, offset = fighter.files.payload(at[0]), at[1]
    for i in range(32):
        op = data[offset + 8 * i]
        if op == 0xDF:
            return True
        if op in (0x01, 0x05, 0x06, 0x07, 0xDE, 0xE4, 0xF6):
            return False
    return False


PARAMETERS = {MTX_MODE: 1, MTX_STORE: 1, MTX_RESTORE: 1, MTX_IDENTITY: 0, MTX_LOAD_4x3: 12, COLOR: 1, NORMAL: 1, TEXCOORD: 1, VTX_16: 2,
              VTX_10: 1, POLYGON_ATTR: 1, TEXIMAGE: 1, PLTT: 1, DIF_AMB: 1, BEGIN: 1}
