#!/usr/bin/env python3
"""The intro bake's debugger writes only where the game has just emptied its data cache.

melonDS's stub writes main memory behind the emulated cache. A write to a word the cache
holds is lost, and the still comes out as another one: in a release build of dev on
2026-12-24 all opponents were Link. So each stop the script writes at is a function the
bake ROM calls right after DC_FlushAll, and before a picture is kept the script compares
what the game had with what the job asked for.
"""
from __future__ import annotations

import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SCRIPT = (ROOT / 'scripts/menus/bake_1p_intro_stills.ps1').read_text(encoding='utf-8-sig')
INTRO = (ROOT / 'src/import/battleship_sc1pintro.c').read_text(encoding='utf-8')
MANAGER = (ROOT / 'src/port/nds_scene_manager.c').read_text(encoding='utf-8')


class IntroBakeStopTest(unittest.TestCase):
    def test_every_stop_that_writes_follows_a_flush(self):
        stops = set(re.findall(r"'break (\w+)'", SCRIPT))
        writes = {'ndsIntroBakeAtScene', 'ndsIntroBakeAtManager', 'ndsIntroBakeAtPlayers',
                  'ndsIntroBakeCaptured'}
        only_look = {'sc1PGameStartScene', 'ndsSyMallocOverflowHalt', '__excpt_entry'}
        self.assertEqual(stops, writes | only_look)
        # In the file that stays in memory during a battle: the scene manager starts these too.
        macro = MANAGER[MANAGER.index('#define NDS_INTRO_BAKE_STOP(where)'):]
        self.assertRegex(macro, r'noipa, used\)\) ndsIntroBakeAt##where')
        self.assertRegex(macro, r'DC_FlushAll\(\); \\\n\s+ndsIntroBakeAt##where\(\);')
        self.assertRegex(INTRO, r'DC_FlushAll\(\);[^\n]*\*/ ndsIntroBakeCaptured\(\);')

    def test_the_game_makes_the_stops(self):
        for name, path in (('Scene', 'src/port/nds_scene_manager.c'),
                           ('Manager', 'src/import/battleship_sc1pmanager.c'),
                           ('Players', 'src/import/battleship_sc1pintro.c')):
            text = (ROOT / path).read_text(encoding='utf-8')
            self.assertRegex(text, r'\n    ndsIntroBakeStopAt%s\(\);' % name)
        self.assertRegex(INTRO, r'ndsIntroBakeStopAtPlayers\(\);[^\n]*\n    sc1PIntroInitVars\(\);')

    def test_a_lost_write_keeps_no_picture(self):
        jobs = SCRIPT[SCRIPT.index('$was = @('):]
        self.assertLess(jobs.index('HALT lost write'), jobs.index('dump binary memory'))
        for value in ('spgame_stage', '$player.fkind', '$player.costume', 'gNdsIntroBakeMember',
                      'gNdsIntroBakeShow', 'gNdsIntroBakeTic'):
            self.assertIn(value + ' != ', jobs[:jobs.index('$cap +=')])


if __name__ == '__main__':
    unittest.main()
