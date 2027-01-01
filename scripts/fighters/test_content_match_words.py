#!/usr/bin/env python3
"""What an added fighter keeps for each player beside FTStruct does not reach the next match.

FTStruct is made anew for a match, a static is not. Kirby with Meta Knight's tornado began a
match with the turn of the last match's, and could not start one in the air if the last one
had ended so; Palutena's dress was still swinging and her light went out where it had been.
Two consoles in one wireless match may have played different ones before (2026-12-24).

So every such static is either emptied in a match's first tick or as the fighter is made
(ndsP4NewMatch, on_init, ndsKirbyMetalResetMatch), or stands below with what makes sure that
nobody reads the last match's value.

And what Kirby holds of a copied fighter goes with a knockout: a Kirby who had swallowed Metal
Mario came back from it still metal and as heavy (2026-12-31).
"""
from __future__ import annotations

import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
PORT = ROOT / 'src/port'

FRESH = {
    'gNdsP4PlayerContent': 'who plays: set for the match before it begins',
    'sNdsP4FindAnimRecent': 'not the players\' but the last four finds in a table of the ROM',
    'gNdsP4TranslationMultiplier': 'set by every status change',
    'gNdsP4EnvColor': 'set by every status change',
    'sNdsP4PreviewContent': 'the menus\' own, set with the preview',
    'sNdsP4KirbyPending': 'the catch writes it, the swallowing behind it reads it',
    'sNdsKirbyMetalFall': 'read only with sNdsKirbyMetalPending, written with it',
    'sNdsP4HitboxDir': 'cleared as a script makes the hitbox',
    'sNdsP4HitboxFgm': 'cleared as a script makes the hitbox',
    'sNdsP4PickedHitKnockback': 'the hit writes it before anybody asks',
    'sNdsP4IkeCounterTaken': 'the counted hit writes it and starts the counterattack',
    'sNdsP4IkeCounterKnockback': 'the counted hit writes it and starts the counterattack',
    'sNdsP4PalutenaCounterTaken': 'the counted hit writes it and starts the counterattack',
    'sNdsP4PalutenaCounterKnockback': 'the counted hit writes it and starts the counterattack',
    'sNdsP4FalcoPhantasmTapBuffer': 'the dash comes ticks after the first look, which fills it',
    'sNdsP4SheikDSPTaps': 'read past frame 10, written from the first',
    'sNdsP4WolfButtonBuffer': 'read past frame 18, written from the first',
    'sNdsP4WarioJimFlag': 'cleared until the slam moves',
}
PLAYERS = re.compile(r'^(?:static )?(?!static|const|extern|typedef|return)(?:volatile )?(?!\w+Desc )\w+ \**'
                     r'((?:s|g)Nds\w+)\[(?:GMCOMMON_PLAYERS_MAX|4)\](?:\[\w+\])*(?: = \{.*|;)', re.M)


def functions(text):
    """name -> body."""
    return {m.group(1): text[m.end():text.index('\n}\n', m.end())]
            for m in re.finditer(r'\n[A-Za-z][^\n;{}]*?(\w+)\([^;{}]*\)\n\{\n', text)}


def left_over(text):
    """The statics of `text` with a value for each player that nobody empties."""
    text = re.sub(r'/\*.*?\*/', '', text.replace('\r\n', '\n'), flags=re.S)
    bodies = functions(text)
    makers = set(re.findall(r'\.on_init = (\w+)', text)) | {'ndsKirbyMetalResetMatch'}
    empties = [body for name, body in bodies.items()
               if name in makers or 'ndsP4NewMatch(' in body]
    return {name for name in PLAYERS.findall(text)
            if not any(re.search(rf'memset\({name},|\b{name}\[[^\]]+\] = ', body)
                       for body in empties)}


class ContentMatchWordsTest(unittest.TestCase):
    def sources(self):
        return {path.name: path.read_text(encoding='utf-8')
                for path in sorted(PORT.glob('nds_p4*.c'))}

    def test_nothing_is_left_for_the_next_match(self):
        found = set()
        for text in self.sources().values():
            found |= left_over(text)
        self.assertEqual(found, set(FRESH))

    def test_the_two_that_were(self):
        for name, asked in (('nds_p4_metaknight.c', {'sNdsP4MetaknightKirby'}),
                            ('nds_p4_palutena.c', {'sNdsP4PalutenaLight', 'sNdsP4PalutenaDress'})):
            text = self.sources()[name].replace('ndsP4NewMatch(', 'ndsNobody(')
            self.assertEqual(left_over(text) - set(FRESH), asked)

    def test_a_new_stock_takes_the_copy_away(self):
        held = re.findall(r'\bu8 (nds_\w*kirby_(?!reserved)\w+);',
                          (ROOT / 'include/ft/fighter.h').read_text(encoding='utf-8'))
        self.assertIn('nds_kirby_metal', held)
        bodies = functions(self.sources()['nds_p4.c'])
        self.assertIn('ndsP4KirbyLoseCopy(fp);', bodies['ndsP4OnInitFighter'])
        lost = bodies['ndsP4KirbyLoseCopy'] + bodies['ndsKirbyMetalClear']
        self.assertIn('ndsKirbyMetalClear(fp);', lost)
        for word in held:
            self.assertIn(f'fp->{word} = 0u;', lost)


if __name__ == '__main__':
    unittest.main()
