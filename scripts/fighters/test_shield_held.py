#!/usr/bin/env python3
"""What the held shield (src/nds/nds_shield_pose.c, ndsShieldHeldTick) rests on.

1. A posed joint's AObjs go back to the pool, Kirby's too. The one motion within a match that
   the generic player parses over what a joint holds is his copy of Donkey Kong's charge
   (FTANIM_FLAG_ANIMJOINT in dFTKirbyMotionDescs): no script of it may show what was there.
   Each is played here as gcParseDObjAnimJoint and gcPlayDObjAnimJoint play it, from fresh
   AObjs and from AObjs full of leftovers.
2. A track that no script sets goes towards the rest pose by the guard's blend
   (ftCommonGuardGetJointTransform): it is there at once with the stick at rest, and stays
   there with any.
"""
import pathlib
import random
import re
import struct
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts' / 'fighters'))
import native_clips  # noqa: E402

CLIPS = ROOT / 'decomp/BattleShip-main/BattleShip_o2r/reloc_animations'
KIND, BASE, TARGET, RATE, RATE_TARGET, LENGTH, INVERT = range(7)


def as_float(word):
    return struct.unpack('>f', struct.pack('>I', word))[0]


def play(clip, at, seed, ticks, begin):
    """The tracks a joint shows in each tick, [(track, value)]; seed None: fresh AObjs."""
    rand = random.Random(seed)
    tracks = [[0, 0.0, 0.0, 0.0, 0.0, 0.0, 1.0] if seed is None else
              [0] + [rand.uniform(-900, 900) for _ in range(6)] for _ in range(10)]
    wait, frame, done, shown = -begin, begin, False, []
    for tick in range(ticks):
        if tick and not done:
            wait -= 1.0
            frame += 1.0
        while not done and wait <= 0.0:
            word = clip.words[at]
            op, flags, payload = word >> 25 & 0x7F, word >> 15 & 0x3FF, float(word & 0x7FFF)
            at += 1
            mine = [tracks[i] for i in range(10) if flags >> i & 1]
            if op in (3, 4, 5, 6, 8, 9, 10, 11):
                for t in mine:
                    t[BASE], t[TARGET] = t[TARGET], as_float(clip.words[at])
                    at += 1
                    if op in (3, 4):
                        t[KIND] = 1
                        if payload:
                            t[RATE] = (t[TARGET] - t[BASE]) / payload
                        t[RATE_TARGET] = 0.0
                    elif op in (10, 11):
                        t[KIND], t[INVERT], t[RATE_TARGET] = 3, payload, 0.0
                    else:
                        t[KIND], t[RATE], t[RATE_TARGET] = 2, t[RATE_TARGET], 0.0
                        if op in (5, 6):
                            t[RATE_TARGET] = as_float(clip.words[at])
                            at += 1
                        if payload:
                            t[INVERT] = 1.0 / payload
                    t[LENGTH] = -wait - 1.0
                if op in (3, 5, 8, 10):
                    wait += payload
            elif op == 7:
                for t in mine:
                    t[RATE_TARGET] = as_float(clip.words[at])
                    at += 1
            elif op in (2, 15):
                wait += payload
            elif op == 12:
                for t in mine:
                    t[LENGTH] += payload
            elif op in (1, 14):
                at = clip.target(at)
            elif op == 0:
                for t in tracks:
                    if t[KIND]:
                        t[LENGTH] += 1.0 + wait
                done = True
            else:
                raise AssertionError(f'command {op}')
        row = []
        for i, t in enumerate(tracks):
            if not t[KIND]:
                continue
            if not done:
                t[LENGTH] += 1.0
            if t[KIND] == 1:
                value = t[BASE] + t[LENGTH] * t[RATE]
            elif t[KIND] == 3:
                value = t[TARGET] if t[INVERT] <= t[LENGTH] else t[BASE]
            else:
                n, x = t[LENGTH], t[LENGTH] * t[INVERT]
                value = (t[BASE] * (2 * x ** 3 - 3 * x * x + 1) + t[TARGET] * (3 * x * x - 2 * x ** 3) +
                         t[RATE] * n * (x - 1) ** 2 + t[RATE_TARGET] * n * (x * x - x))
            row.append((i, value))
        shown.append(row)
    return shown


def reads_leftovers(clip, at, begins=(0.0, 1.0, 7.0, 31.0)):
    return any(play(clip, at, None, 300, begin) != play(clip, at, seed, 300, begin)
               for begin in begins for seed in (1, 2))


class ShieldHeldTests(unittest.TestCase):
    @unittest.skipUnless(CLIPS.is_dir(), 'the game\'s files are not here')
    def test_kirbys_charge_shows_nothing_of_what_was_there(self):
        table = (ROOT / 'decomp/BattleShip-main/decomp/src/ft/ftdata.c').read_text(encoding='utf-8')
        table = table[table.index('FTMotionDesc dFTKirbyMotionDescs[]'):]
        played = set(re.findall(r'&ll(\w+)FileID[^\n]*ANIMJOINT', table[:table.index('\n};')]))
        self.assertEqual({name for name in played if 'Appear' not in name},
                         {'FTKirbyAnimDKStaringGround', 'FTKirbyAnimDKStaringAir'})
        for name in ('FTKirbyAnim153', 'FTKirbyAnim154'):
            clip = native_clips.Clip((CLIPS / name).read_bytes())
            scripts = clip.table()
            self.assertEqual(len(scripts), 17)
            for at in scripts:
                self.assertFalse(reads_leftovers(clip, at), (name, hex(at)))
        # The same scripts without their first command do.
        found = 0
        for at in scripts:
            word = clip.words[at]
            values = bin(word >> 15 & 0x3FF).count('1')
            found += reads_leftovers(clip, at + 1 + (2 * values if word >> 25 in (5, 6) else values), (0.0,))
        self.assertGreater(found, 10)

    def test_the_blend_ends_at_the_rest_pose(self):
        source = (ROOT / 'decomp/BattleShip-main/decomp/src/ft/ftcommon/ftcommonguard1.c').read_text(encoding='utf-8')
        self.assertIn('((joint->rotate.vec.f.x - dobjdesc->rotate.x) * range) + dobjdesc->rotate.x', source)
        single = lambda x: struct.unpack('<f', struct.pack('<f', x))[0]
        rand = random.Random(3)
        for _ in range(2000):
            joint, rest = single(rand.uniform(-900, 900)), single(rand.choice((0.0, rand.uniform(-300, 300))))
            blended = single(single(single(joint - rest) * 0.0) + rest)
            self.assertEqual(struct.pack('<f', blended), struct.pack('<f', rest))
            out = single(rand.random())
            stays = single(single(single(rest - rest) * out) + rest)
            self.assertEqual(struct.pack('<f', stays), struct.pack('<f', rest))


if __name__ == '__main__':
    unittest.main()
