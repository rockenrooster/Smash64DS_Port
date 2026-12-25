"""What the source's material scripts do over time: sys/objanim.c's
gcParseMObjMatAnimJoint and gcPlayMObjMatAnim on the stage files themselves.

compile_nds_stage_gx.py makes the stage programs' motion tables from it. The
tests hold it against a table of the source's formulas; on 2026-12-25 it was
compared tick by tick with the port's own player in the memory of five matches
(Planet Zebes, Yoshi's Island, Saffron City, Mushroom Kingdom, Meta Crystal).
"""
import struct
from dataclasses import dataclass, field

# nGCAnimTrackMaterialStart + bit, and nGCAnimTrackMaterialSubStart + bit.
TRACKS = ('picture', 'trau', 'trav', 'scau', 'scav', 'next', 'scrollu', 'scrollv', 'lfrac', 'palette')
COLOURS = ('prim', 'env', 'blend', 'light1', 'light2')
WHOLE = ('picture', 'next')
LONGEST_LOOP = 1024     # ticks: Mushroom Kingdom's Koopas take 800


def _f32(word):
    return struct.unpack('>f', struct.pack('>I', word))[0]


@dataclass
class MObjSub:
    """The fields of an MObjSub that its display list is made from
    (objtypes.h, objdisplay.c gcDrawMObjForDObj)."""
    flags: int
    sprites: object
    palettes: object
    start: dict
    image_width: int        # unk08
    margin: int             # unk0A
    tile: tuple             # unk0C, unk0E: the first tile's window
    scroll: tuple           # unk38, unk3A: the second's
    rule: int               # unk10: how the origins are made of the values
    halves: tuple           # unk24, unk28, unk44: rule 1's

    @classmethod
    def read(cls, resource, offset):
        half = lambda at: struct.unpack_from('>H', resource.payload, offset + at)[0]
        real = lambda at: struct.unpack_from('>f', resource.payload, offset + at)[0]
        word = lambda at: struct.unpack_from('>I', resource.payload, offset + at)[0]
        start = dict(picture=0, next=0, palette=0.0, lfrac=resource.payload[offset + 0x54] / 255.0,
                     trau=real(0x14), trav=real(0x18), scau=real(0x1C), scav=real(0x20),
                     scrollu=real(0x3C), scrollv=real(0x40), prim=word(0x50), env=word(0x58),
                     blend=word(0x5C), light1=word(0x60), light2=word(0x64))
        return cls(half(0x30), resource.pointer_at(offset + 4), resource.pointer_at(offset + 0x2C), start,
                   half(0x08), half(0x0A), (half(0x0C), half(0x0E)), (half(0x38), half(0x3A)),
                   word(0x10), (real(0x24), real(0x28), real(0x44)))

    def origins(self, values):
        """(uls, ult) of tiles 0 and 1 in quarter texels, as the source
        truncates them."""
        scau, scav = values['scau'], values['scav']
        trau, scrollu = values['trau'], values['scrollu']
        if self.rule == 1:
            left, size, other = self.halves
            scau *= 0.5
            trau, scrollu = (((u - start) + 1.0 - size * 0.5) * 0.5 for u, start in ((trau, left), (scrollu, other)))
        out = []
        for tile, ((width, height), u, v) in enumerate(((self.tile, trau, values['trav']),
                                                        (self.scroll, scrollu, values['scrollv']))):
            if self.rule == 2 and tile == 0:
                uls, ult = width * u, height * v
            else:
                uls, ult = width * u + self.margin, ((1.0 - scav) - v) * height + self.margin
            uls = int(uls / scau * 4.0) if abs(scau) > 1 / 65535 else 0
            ult = int(ult / scav * 4.0) if abs(scav) > 1 / 65535 else 0
            out.append((max(uls, 0), max(ult, 0)) if self.rule == 2 and tile == 0 else (uls, ult))
        return out


@dataclass
class _Track:
    kind: str = ''
    base: float = 0.0
    target: float = 0.0
    rate_base: float = 0.0
    rate_target: float = 0.0
    invert: float = 0.0
    length: float = 0.0


@dataclass
class Player:
    """One material's script, a tick() at a time; `values` as the MObj has
    them. `looped` counts the script's jumps back (SetAnim)."""
    resources: dict
    at: tuple
    values: dict
    wait: float = None
    ended: bool = False
    looped: int = 0
    tracks: dict = field(default_factory=dict)

    def _word(self):
        asset, offset = self.at
        self.at = (asset, offset + 4)
        return struct.unpack_from('>I', self.resources[asset].payload, offset)[0]

    def _target(self):
        asset, offset = self.at
        ref = self.resources[asset].pointer_at(offset)
        self.at = (ref.asset_id, ref.offset)

    def tick(self):
        if self.ended:
            return
        if self.wait is None:
            self.wait = 0.0
        else:
            self.wait -= 1.0
            if self.wait > 0.0:
                return self._play()
        for _ in range(4096):
            word = self._word()
            op, flags, payload = word >> 25, (word >> 15) & 0x3FF, float(word & 0x7FFF)
            if op == 0:                                     # End
                for track in self.tracks.values():
                    track.length += 1.0 + self.wait
                self.ended = True
                return self._play(0.0)
            if op == 2:                                     # Wait
                self.wait += payload
            elif op in (1, 14):                             # Jump, SetAnim
                self._target()
                self.looped += op == 14
            elif op == 7:                                   # SetTargetRate
                for bit, name in enumerate(TRACKS):
                    if flags >> bit & 1:
                        self.tracks.setdefault(name, _Track()).rate_target = _f32(self._word())
            elif op == 12:                                  # further into its ramp
                for bit, name in enumerate(TRACKS):
                    if flags >> bit & 1:
                        self.tracks.setdefault(name, _Track()).length += payload
            elif op in (3, 4, 5, 6, 8, 9, 10, 11, 17, 18, 19, 20):
                names = COLOURS if op >= 17 else TRACKS
                for bit, name in enumerate(names):
                    if flags >> bit & 1:
                        self._set(self.tracks.setdefault(name, _Track()), op, payload)
                if op in (3, 5, 8, 10, 17, 19):             # the ones that block
                    self.wait += payload
            else:
                raise ValueError(f'A script command no stage material uses: {op}')
            if self.wait > 0.0:
                return self._play()
        raise ValueError('A material script that never waits')

    def _set(self, track, op, payload):
        value = self._word()
        track.base, track.target = track.target, value if op >= 17 else _f32(value)
        track.length = -self.wait - 1.0
        if op in (3, 4):
            track.kind, track.rate_target = 'linear', 0.0
            if payload:
                track.rate_base = (track.target - track.base) / payload
        elif op in (10, 11, 17, 18):
            track.kind, track.invert, track.rate_target = 'step', payload, 0.0
        else:
            track.kind = 'cubic' if op < 17 else 'colour'
            if op < 17:
                track.rate_base = track.rate_target
                track.rate_target = _f32(self._word()) if op in (5, 6) else 0.0
            if payload:
                track.invert = 1.0 / payload

    def _play(self, speed=1.0):
        for name, track in self.tracks.items():
            track.length += speed
            length, invert = track.length, track.invert
            if track.kind == 'linear':
                value = track.base + length * track.rate_base
            elif track.kind == 'step':
                value = track.target if invert <= length else track.base
            elif track.kind == 'cubic':
                part = length * invert
                cube, square = 2.0 * part ** 3, 3.0 * part ** 2
                value = (track.base * (cube - square + 1.0) + track.target * (square - cube) +
                         track.rate_base * length * (part * part - 2.0 * part + 1.0) +
                         track.rate_target * length * (part * part - part))
            else:
                mix = max(0, min(256, int(length * invert * 256.0)))
                value = sum(((((track.base >> s & 255) * (256 - mix) + (track.target >> s & 255) * mix) >> 8) << s)
                            for s in (24, 16, 8, 0))
            self.values[name] = int(value) if name in WHOLE else value


def loop(resources, mobj, script):
    """A material's MObjSub and its values, a dict a tick, over the one loop
    its script settles into (tick 0: the start of a loop)."""
    sub = MObjSub.read(resources[mobj[0]], mobj[1])
    player = Player(resources, script, dict(sub.start))
    ticks, starts = [], [0]
    while len(starts) < 4 and len(ticks) < 4 * LONGEST_LOOP:
        looped = player.looped
        player.tick()
        if player.looped != looped:
            starts.append(len(ticks))
        ticks.append(dict(player.values))
        if player.ended:
            return sub, ticks
    if len(starts) < 4 or starts[3] - starts[2] != starts[2] - starts[1]:
        raise ValueError('A material script without a steady loop')
    return sub, ticks[starts[2]:starts[3]]
