#!/usr/bin/env python3
"""Who climbs a ledge begins the second part on the stage.

ftCommonCliffCommon2UpdateCollData puts him 5 units inside the corner, and his first step is
where the clip's root begins. If that is behind the corner he falls
(ftCommonCliffClimbCommon2ProcMap), catches the ledge again, and so on: Palutena, whose climb
is Ultimate's, 27.75 units behind it (owner's DS, 2026-12-24). Who attacks or rolls from the
ledge is held at the corner.
"""
import hashlib
import json
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
STAGING = ROOT / 'builds/p4-staging/extra-96621af/ssb64asm.z64'
EXPORT = ROOT / 'builds/p4-staging/export-x'
sys.path[:0] = [str(ROOT / 'scripts/p6'), str(ROOT / 'scripts/p4')]
CLIMB_2 = (76, 79)          # nFTCommonMotionCliffClimbQuick2, -Slow2
INSIDE = -4.0               # the 5 units, for a fighter 1.25 times the size


def first_step(clip):
    """Where the root begins, in units along the way he faces."""
    root = clip.streams.get(0)
    track = root.tracks.get(6) if root else None
    return float(track.values[0]) / 4 if track else 0.0


class LedgeClimbTest(unittest.TestCase):
    @unittest.skipUnless(STAGING.exists() and EXPORT.is_dir(), 'needs the added fighters\' files')
    def test_every_added_fighter_begins_on_the_stage(self):
        import anim
        import remix_rom
        rom = remix_rom.Rom(STAGING)
        behind = {}
        for made in sorted(EXPORT.glob('*/resolved.json')):
            resolved = json.loads(made.read_text(encoding='utf-8'))
            motions = resolved['motions']
            spec = ROOT / 'scripts/p6' / made.parent.name / 'spec.json'
            if spec.exists() and hashlib.sha256(spec.read_bytes()).hexdigest() != \
                    resolved.get('authored', {}).get('spec_sha256'):
                continue            # an export of another day's recipe
            for motion in CLIMB_2:
                file_id = motions[motion]['anim_file_id']
                own = made.parent / 'o2r' / f'{file_id:x}'
                step = first_step(anim.decode(own.read_bytes() if own.exists() else rom.o2r(file_id)))
                if step < INSIDE:
                    behind[f'{made.parent.name} {motion}'] = step
        self.assertEqual(behind, {})

    def test_palutenas_recipes_meet_at_the_corner(self):
        for speed in ('quick', 'slow'):
            first, second = (json.loads((ROOT / f'art/p6/palutena/anims/cliff_climb_{speed}{part}.json').read_text(
                encoding='utf-8'))['ultimate']['transn'] for part in (1, 2))
            self.assertEqual((first['ahead'], second['ahead']), ([0, 27.75], [27.75, 0]))


if __name__ == '__main__':
    unittest.main()
