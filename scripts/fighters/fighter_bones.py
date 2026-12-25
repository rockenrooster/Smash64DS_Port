"""The bones an electric hit shows, as finished draw lists: the walk on the PC.
For generate_fighter_bones.py.

A fighter's FTAttributes.skeleton names one table or two of display lists, one a
joint (ftDisplayMainDrawSkeleton, ft/ftdisplaymain.c). This walks them as the source
draws them, joint by joint in the order of his tree, the vertex cache and the RDP's
state going on from one to the next, and writes the DS's commands: a matrix at the
head of each joint, then its triangles.

- An entry is one list under the joint's matrix, or a pair: the first is drawn before
  it, under the parent's (Samus). A corner keeps the matrix it was loaded under.
- A call of segment 0x0E runs one of the joint's materials (gcDrawMObjForDObj), so
  Kirby's and Jigglypuff's take their costume's colour.
- Kirby's and Jigglypuff's second set stands under the script's dark colour
  (dGMColScriptsFighterDamageElectricSamusSub): but for a list marked
  FTPARTS_FLAG_NOFOG it is that colour alone, whatever its texture and light.
"""
import struct
from collections import Counter
from dataclasses import dataclass
from types import SimpleNamespace

import fighter_preview_lists as lists
import fighter_preview_source as source
import generate_nds_native_owners as owners
import p4_native_owner
import remix_rom
import stage_preview_material as rdp

COMMON = source.JOINT_COMMON_START
FLAG_PAIR, FLAG_NOFOG = 1, 0x40
DARK = 0x14 >> 3                        # SetColor1(0x14, 0x14, 0x14, 0xFF) in five bits
GEOM_LIGHTING, GEOM_CULL_BACK, GEOM_CULL_FRONT = 0x20000, 0x400, 0x200
SEGMENT_MATERIAL = 0x0E
CULL_BACK, CULL_FRONT, CULL_NONE = 2 << 6, 1 << 6, 3 << 6
OPAQUE_ID, CLEAR_ID = 1, 2              # polygon ids: a see-through one is not under its own kind
STRIP = 2
IGNORED = {0x00, 0xE6, 0xE7, 0xE8, 0xE9, 0xED, 0xEE, 0xF8}  # syncs, scissor, prim depth, fog colour


class BonesError(SystemExit):
    pass


@dataclass(frozen=True)
class Corner:
    joint: int                  # whose matrix it was loaded under
    place: tuple                # whole model units
    texel: int | None           # a TEXCOORD word
    colour: int                 # a COLOR word, a NORMAL one where the run is lit


@dataclass
class Run:
    picture: object             # lists.Picture or None
    attributes: int             # POLYGON_ATTR
    shade: int | None           # DIF_AMB of a lit run
    triangles: list


def files_of(fighter):
    """His Main and Model, and what else the lists name: nine of the twelve have the
    two pictures of file 299."""
    index = None
    files = fighter.files
    for asset in sorted({slot[1] for slot in files.o2r[fighter.model].slots.values()} - set(files.o2r)):
        if fighter.export is not None:
            raise BonesError(f'{fighter.name}: a list of file {asset}')
        index = index or remix_rom.battleship_o2r_index(source.BATTLESHIP / 'yamls/us')
        o2r = p4_native_owner.O2RFile(source.BATTLESHIP / 'BattleShip_o2r' / index[asset][0] / index[asset][1])
        files.o2r[asset] = o2r
        files.files[asset] = SimpleNamespace(source={'payload': o2r.data})


def tables(fighter):
    """[[(joint, place of its list or pair, flags)]], a list a set."""
    at = fighter.pointer('skeleton')
    if at is None:
        return []
    f = fighter.files
    sets = [f.ptr(at[0], at[1] + 4 * i) for i in (1, 2)]
    ends = [p[1] for p in sets + [at] if p is not None]
    out = []
    for p in sets:
        if p is None:
            continue
        rows = [(i + COMMON, f.ptr(p[0], p[1] + 8 * i), f.u32(p[0], p[1] + 8 * i + 4) >> 24)
                for i in range(fighter.joint_tree(fighter.detail)[1])
                if p[1] + 8 * i < min((e for e in ends if e > p[1]), default=1 << 30)]
        out.append([r for r in rows if r[1] is not None])
    return out


def parents(fighter):
    """{joint: its parent} by the DObjDescs' depths; the first joint hangs from the
    last of the four the game makes itself."""
    (asset, tree), count = fighter.joint_tree(fighter.detail)
    out, last = {}, {}
    for i in range(count):
        depth = fighter.files.u32(asset, tree + 44 * i) & 0xFFF
        out[i + COMMON] = last.get(depth - 1, COMMON - 1)
        last[depth] = i + COMMON
    return out


def materials(fighter, view, joint, costume):
    """A joint's MObjs in this costume."""
    first = source.FIRST_PARTS.get(fighter.parent, {}).get(joint)
    rows = [r for r in fighter.rows if r[4][0] == 'joint' and r[4][1] == joint - COMMON]
    if first is not None:
        rows = [r for r in fighter.rows if r[4][0] == 'mp' and r[4][1:3] == (joint - COMMON, first)] or rows
    if not rows:
        return []
    _, objects, scripts = rows[-1][:3]
    return [lists.Material(view, at, scripts[i] if i < len(scripts) else None, costume) for i, at in enumerate(objects)]


class Walk:
    """One set in one costume: `joints` {joint: [Run]} in drawing order."""

    def __init__(self, fighter, rows, costume, dark, textures):
        self.fighter, self.files, self.textures = fighter, fighter.files, textures
        self.view = lists.View(fighter.files)
        self.state = lists.State(fighter.model)
        self.cache = [None] * 32
        self.joints = {}
        made = {i + COMMON for i in fighter.selected()}
        parent = parents(fighter)
        for joint, at, flags in rows:
            if joint not in made:
                continue
            self.runs = self.joints.setdefault(joint, [])
            self.dark = dark and not flags & FLAG_NOFOG
            pair = [(parent[joint], self.files.ptr(*at)), (joint, self.files.ptr(at[0], at[1] + 4))] \
                if flags & 15 == FLAG_PAIR else [(joint, at)]
            if flags & 15 > FLAG_PAIR:
                raise BonesError(f'{fighter.name}: joint {joint} has flags {flags:#x}')
            for binding, start in pair:
                if start is None:
                    continue
                self.state.begin()
                self.materials = materials(fighter, self.view, joint, costume) if binding == joint else []
                self.binding = binding
                self.run(start, 0)

    def run(self, at, depth):
        s, (asset, offset) = self.state, at
        data = self.files.payload(asset)
        if depth > 8:
            raise BonesError(f'{self.fighter.name}: lists without end')
        while True:
            w0, w1 = struct.unpack_from('>II', data, offset)
            op, target = w0 >> 24, self.files.ptr(asset, offset + 4)
            offset += 8
            if op == 0xDF:
                return
            if op == 0xDE:
                if target is not None:
                    self.run(target, depth + 1)
                elif w1 >> 24 == SEGMENT_MATERIAL:
                    index = (w1 & 0xFFFFFF) // 8
                    if index < len(self.materials):
                        self.materials[index].apply(s)
                    elif not self.dark:         # (Meta Knight's joints lack Jigglypuff's materials.)
                        raise BonesError(f'{self.fighter.name}: material {index} of {len(self.materials)}')
                else:
                    raise BonesError(f'{self.fighter.name}: a list at {w1:#x}')
                if w0 >> 16 & 0xFF:
                    return
            elif op == 0x01:
                self.vertices(w0, target)
            elif op == 0x02:
                self.change(w0, w1)
            elif op in (0x05, 0x06, 0x07):
                self.triangle(w0)
                if op != 0x05:
                    self.triangle(w1)
            elif op == 0xD7:
                s.set_texture(w0, w1)
            elif op == 0xD9:
                s.geometry = s.stats.geometry_mode = ((s.geometry & w0) | w1) & 0xFFFFFF
            elif op in (0xE2, 0xE3, 0xEF):
                lists.twin.apply_othermode(s.stats, w0, w1)
                s.othermode_h, s.othermode_l = s.stats.othermode_h, s.stats.othermode_l
            elif op == 0xFC:
                s.set_combine(w0, w1)
            elif op == 0xFD:
                s.set_image(w0, target)
            elif op == 0xF5:
                s.set_tile(w0, w1)
            elif op == 0xF2:
                s.set_tile_size(w0, w1)
            elif op in (0xF3, 0xF4):
                s.load(rdp.LOAD_BLOCK if op == 0xF3 else rdp.LOAD_TILE, w0, w1)
            elif op == 0xF0:
                s.load_tlut(w1)
            elif op == 0xFA:
                s.set_prim(w0, w1)
            elif op == 0xFB:
                s.env = w1
            elif op == 0xF9:
                s.blend = w1
            elif op == 0xDB and w0 >> 16 & 0xFF == lists.twin.MW_LIGHTCOL:
                if w0 & 0xFFFF in (0x00, 0x04):
                    s.light1 = w1
                elif w0 & 0xFFFF in (0x18, 0x1C):
                    s.light2 = w1
            elif op not in IGNORED:
                raise BonesError(f'{self.fighter.name}: command {op:#x}')

    def vertices(self, w0, at):
        count, end = w0 >> 12 & 0xFF, (w0 & 0xFF) >> 1
        if at is None or end > 32 or end < count:
            raise BonesError(f'{self.fighter.name}: {count} vertices up to {end}')
        data = self.files.payload(at[0])
        for i in range(count):
            x, y, z, _, u, v, rgba = struct.unpack_from('>3hH2hI', data, at[1] + 16 * i)
            self.cache[end - count + i] = self.binding, (x, y, z), (u, v), rgba

    def change(self, w0, w1):
        """G_MODIFYVTX: a vertex in the cache gets other texture coordinates, which
        the microcode takes as already scaled."""
        slot = (w0 & 0xFFFF) >> 1
        if w0 >> 16 & 0xFF != 0x14 or slot > 31 or self.cache[slot] is None:
            raise BonesError(f'{self.fighter.name}: a change {w0:#x}')
        joint, place, _, rgba = self.cache[slot]
        self.cache[slot] = joint, place, struct.unpack('>2h', struct.pack('>I', w1)), rgba

    def triangle(self, word):
        s, r = self.state.stats, self.state
        corners = [self.cache[(word >> shift & 0xFF) >> 1] for shift in (16, 8, 0)]
        if None in corners:
            raise BonesError(f'{self.fighter.name}: a triangle of a vertex nobody loaded')
        cull = {0: CULL_NONE, GEOM_CULL_BACK: CULL_BACK, GEOM_CULL_FRONT: CULL_FRONT}[
            r.geometry & (GEOM_CULL_BACK | GEOM_CULL_FRONT)]
        picture = coordinates = shade = None
        alpha, lit = 31, bool(r.geometry & GEOM_LIGHTING) and not self.dark
        if not self.dark:
            if r.uses_texture:
                coordinates = lists.twin.texture_params(s)
                image, sampler = self.textures.resolve(r, False)
                picture = lists.Picture(image, sampler & ~rdp.TEX_TEXCOORD)
            alpha = r.alpha(corners[0][3])
            if lit:
                shade = lists.shade_word(r.light1, r.light2, r.prim if r.lit_primitive or r.uses_colour(rdp.C_PRIM) else None)
        key = picture, cull | alpha << 16 | lit | (OPAQUE_ID if alpha == 31 else CLEAR_ID) << 24, shade
        if alpha == 0:
            return              # the DS draws a wire frame
        out = []
        for joint, place, (u, v), rgba in corners:
            colour = DARK * 0x421 if self.dark else owners._pack_ds_normal_from_rgba(rgba) if lit else tone(r, rgba, picture is not None)
            texel = lists.twin.uv_word((0, 0, 0, u, v), coordinates) if picture else None
            out.append(Corner(joint, place, texel, colour))
        if not self.runs or (self.runs[-1].picture, self.runs[-1].attributes, self.runs[-1].shade) != key:
            self.runs.append(Run(*key, []))
        self.runs[-1].triangles.append(tuple(out))


def tone(state, rgba, textured):
    """An unlit corner's colour as the combiner makes it for a white texel, five bits a
    channel: the DS multiplies the texel in. (State.colour is the game renderer's choice of
    one of its inputs.)"""
    def combined(texel):
        held = [0.0] * 3
        for second in (False, True)[:2 if state.two_cycle else 1]:
            inputs = {rdp.C_COMBINED: held, rdp.C_TEXEL0: [texel] * 3}
            for slot, word in ((rdp.C_PRIM, state.prim), (rdp.C_SHADE, rgba), (rdp.C_ENV, state.env)):
                inputs[slot] = [(word >> shift & 0xFF) / 255 for shift in (24, 16, 8)]
            values = []
            for slot, zero in zip(state.cycle(second)[0], (rdp.C_ZERO_AB, rdp.C_ZERO_AB, rdp.C_ZERO_C, rdp.C_ZERO_D)):
                if slot != zero and slot not in inputs:
                    raise BonesError(f'a combiner that reads {slot}')
                values.append(inputs.get(slot, [0.0] * 3))
            held = [(a - b) * c + d for a, b, c, d in zip(*values)]
        return held
    if not state.combine_count or textured and any(combined(0.0)):
        raise BonesError('a combiner the DS has no like of')
    return sum(int(min(max(v, 0.0), 1.0) * 255 + 0.5) >> 3 << 5 * i for i, v in enumerate(combined(1.0)))


def form_of(walks):
    """How the corners are written (lists.corner_of)."""
    reach = max((c if c >= 0 else -c - 1) for w in walks for runs in w.joints.values() for run in runs
                for t in run.triangles for corner in t for c in corner.place)
    return lists.CORNER_UNIT if reach <= 511 else lists.CORNER_HALF if reach <= 1022 else lists.CORNER_FINE


def commands(walk, form):
    """[(joint, [(opcode, parameters)])]: each matrix that is loaded, a joint's
    triangles behind it. A corner under another joint's matrix restores it from the
    slot that joint has stored it in."""
    foreign = {j for joint, runs in walk.joints.items() for run in runs for t in run.triangles
               if any(c.joint != joint for c in t) for j in (joint, *(c.joint for c in t))}
    slots = {joint: i for i, joint in enumerate(sorted(foreign))}
    if len(slots) > 30:
        raise BonesError('more matrices than the engine keeps')
    write = lists.Emitter.position
    pen = SimpleNamespace(corner=form)
    out = []
    order = sorted(set(joint for joint, runs in walk.joints.items() if any(run.triangles for run in runs)) | foreign)
    for joint in order:
        root = [(lists.MTX_LOAD_4x3, 'world')]
        if joint in slots:
            root.append((lists.MTX_STORE, (slots[joint],)))
        for run in walk.joints.get(joint, []):
            root.append((lists.TEXIMAGE, run.picture if run.picture else (0,)))
            if run.shade is not None:
                root.append((lists.DIF_AMB, (run.shade,)))
            root.append((lists.POLYGON_ATTR, (run.attributes,)))
            colour = lists.NORMAL if run.attributes & 1 else lists.COLOR
            groups, active = [], joint
            for mixed, triangles in split(run.triangles, joint):
                if mixed:
                    groups += [(0, t) for t in triangles]
                else:
                    keys = sorted({c for t in triangles for c in t}, key=lambda c: (c.place, c.texel or 0, c.colour))
                    number = {c: i for i, c in enumerate(keys)}
                    groups += [(kind, [keys[i] for i in ids]) for kind, ids in
                               strips([tuple(number[c] for c in t) for t in triangles])]
            kind = None
            for want, corners in groups:
                if want != 0 or kind != 0:
                    root.append((lists.BEGIN, (want,)))
                kind = want
                for c in corners:
                    if c.joint != active:
                        root.append((lists.MTX_RESTORE, (slots[c.joint],)))
                        active = c.joint
                    root.append((colour, (c.colour,)))
                    if c.texel is not None:
                        root.append((lists.TEXCOORD, (c.texel,)))
                    root.append(write(pen, tuple(16 * v for v in c.place)))
            if active != joint:
                root.append((lists.MTX_RESTORE, (slots[joint],)))
        out.append((joint, root))
    return out


def strips(triangles):
    """owners._stripify_run's groups, with every triangle wound as in the source. It takes
    a mesh for wound one way throughout: a triangle that is wound against its neighbours
    (Wolf, King Dedede, the piano) comes out of a strip turned, and stands alone here."""
    alone = []
    while True:
        groups = owners._stripify_run(triangles, 2)
        made = Counter()
        for kind, ids in groups:
            made.update(turned(t) for t in (
                [(ids[n], ids[n + 1], ids[n + 2]) if n % 2 == 0 else (ids[n + 1], ids[n], ids[n + 2]) for n in range(len(ids) - 2)]
                if kind == STRIP else [tuple(ids)]))
        against = Counter(turned(t) for t in triangles) - made
        if not against:
            return groups + [(0, list(t)) for t in alone]
        rest = []
        for t in triangles:
            if against[turned(t)] > 0:
                against[turned(t)] -= 1
                alone.append(t)
            else:
                rest.append(t)
        triangles = rest


def split(triangles, joint):
    """The triangles in groups: those of this joint's own corners, and those that hang
    from another one too, which stay as they come."""
    out = []
    for t in triangles:
        mixed = any(c.joint != joint for c in t)
        if not out or out[-1][0] != mixed:
            out.append((mixed, []))
        out[-1][1].append(t)
    return out


@dataclass(frozen=True)
class Colours:
    """A COLOR or DIF_AMB as every costume has it."""
    words: tuple


def fold(costumes):
    """One list for all costumes ([(joint, commands)] a costume): what differs is a
    colour (Colours) or a picture (lists.Shown)."""
    first = costumes[0]
    if any([(j, [op for op, _ in c]) for j, c in other] != [(j, [op for op, _ in c]) for j, c in first] for other in costumes):
        raise BonesError('costumes of different shapes')
    out = []
    for r, (joint, root) in enumerate(first):
        row = []
        for i, (op, value) in enumerate(root):
            values = tuple(c[r][1][i][1] for c in costumes)
            if op == lists.TEXIMAGE and isinstance(value, lists.Picture):
                if len({v.sampler for v in values}) != 1:
                    raise BonesError('a picture sampled in two ways')
                row.append((op, lists.Shown(values)))
            elif op in (lists.COLOR, lists.DIF_AMB):
                row.append((op, Colours(tuple(v[0] for v in values))))
            elif len(set(values)) != 1:
                raise BonesError(f'command {op:#x} differs between costumes')
            else:
                row.append((op, value))
        out.append((joint, row))
    return out


def shorten(roots):
    """The same drawing without what the engine holds already. A colour stands until
    the next one, over matrices too; a normal's is made under the matrix, light and
    shade it finds."""
    out, held = [], {}
    for joint, root in roots:
        row, pending = [], None
        for op, value in root:
            if op == lists.POLYGON_ATTR:
                pending = value
                continue
            if op == lists.BEGIN:
                if pending is not None and pending != held.get(lists.POLYGON_ATTR):
                    row.append((lists.POLYGON_ATTR, pending))
                    held[lists.POLYGON_ATTR] = pending
                    held.pop(lists.NORMAL, None)
                pending = None
                row.append((op, value))
                continue
            if op in (lists.MTX_LOAD_4x3, lists.MTX_RESTORE):
                held.pop(lists.NORMAL, None)
            elif op in (lists.TEXIMAGE, lists.DIF_AMB, lists.COLOR, lists.NORMAL, lists.TEXCOORD):
                if held.get(op) == value:
                    continue
                held[op] = value
                for other in {lists.TEXIMAGE: (lists.TEXCOORD,), lists.DIF_AMB: (lists.NORMAL,),
                              lists.COLOR: (lists.NORMAL,), lists.NORMAL: (lists.COLOR,)}.get(op, ()):
                    held.pop(other, None)
            row.append((op, value))
        out.append((joint, row))
    return out


def drawn(roots):
    """Every triangle the engine makes of the lists, in order, each corner with all it
    depends on: the check of commands and shorten."""
    out = []
    matrix = colour = shade = texture = attributes = pending = texel = None
    stored, corners, kind = {}, [], 0
    for joint, root in roots:
        for op, value in root:
            if op == lists.MTX_LOAD_4x3:
                matrix = joint
            elif op == lists.MTX_STORE:
                stored[value] = matrix
            elif op == lists.MTX_RESTORE:
                matrix = stored[value]
            elif op == lists.TEXIMAGE:
                texture = value
            elif op == lists.DIF_AMB:
                shade = value
            elif op == lists.POLYGON_ATTR:
                pending = value
            elif op == lists.COLOR:
                colour = 'colour', value
            elif op == lists.NORMAL:
                colour = 'normal', value, matrix, shade
            elif op == lists.TEXCOORD:
                texel = value
            elif op == lists.BEGIN:
                attributes, pending = pending if pending is not None else attributes, None
                kind, corners = value[0], []
            else:
                corners.append((matrix, value, colour, texture, texel if texture != (0,) else None, attributes))
                n = len(corners)
                if kind == 0 and n % 3 == 0:
                    out.append(tuple(corners[-3:]))
                elif kind == STRIP and n >= 3:
                    a, b, c = corners[-3:]
                    out.append((a, b, c) if n & 1 else (b, a, c))
    return out


def turned(triangle):
    """A triangle from its smallest corner on: the same however it was started."""
    i = min(range(3), key=lambda k: repr(triangle[k]))
    return triangle[i:] + triangle[:i]


def sets(fighter):
    """[(form, [(joint, commands)])] of a fighter, one a set, for all his costumes."""
    out = []
    files_of(fighter)
    shared = rdp.Textures(lists.View(fighter.files))
    rows = tables(fighter)
    for number, table in enumerate(rows):
        walks = [Walk(fighter, table, c, number == 1, shared) for c in fighter.costumes]
        form = form_of(walks)
        whole = [commands(w, form) for w in walks]
        pen = SimpleNamespace(corner=form)
        want = Counter(turned(tuple((c.joint, lists.Emitter.position(pen, tuple(16 * v for v in c.place))[1]) for c in t))
                       for runs in walks[0].joints.values() for run in runs for t in run.triangles)
        if Counter(turned(tuple(c[:2] for c in t)) for t in drawn(whole[0])) != want:
            raise BonesError(f'{fighter.name}: set {number + 1} draws other triangles than the source')
        folded = fold(whole)
        short = shorten(folded)
        if drawn(short) != drawn(folded):
            raise BonesError(f'{fighter.name}: set {number + 1} draws something else when shortened')
        out.append((form, short, walks[0]))
    return out
