"""Small numbers in the game's files, after the loader has turned them word by word (2026-12-23).

A file is big-endian; the loader turns every 32-bit word, so a whole word is right and what is
smaller stands in the other half, or in reverse. Each kind of data that has such fields is put
right somewhere: after the load, or where it is read. Three were read as they lay: the items'
weights (scripts/items/test_item_weights.py), and these two:

- Falcon Dive's table of where the victim hangs, a pair (x, y) for every fighter: x and y had
  changed places, Donkey Kong hung 250 to the side and 100 up instead of 100 and 250.
- The hits of Venusaur and Porygon, who come out of Saffron City's door: the timer of the first
  row read 128, so its 20 and 18 damage never came.

The list of types at the end holds the file data's others to what was checked then."""
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/menus'))
from source_test_helpers import function

DATA = ROOT / 'decomp/BattleShip-main/decomp/src/relocData'
ITEMS = (ROOT / 'src/import/battleship_item_link_core.c').read_text(encoding='utf-8')
HEADER = (ROOT / 'include/it/item.h').read_text(encoding='utf-8')
DIVE = (ROOT / 'src/import/battleship_ftcommon_capturecaptain.c').read_text(encoding='utf-8')

# What has a field smaller than a word, and who puts it right.
CHECKED = {
    'MPItemWeights': 'ndsItItemWeight', 'Vec2h': 'NdsVec2hTurned', 'ITMonsterEvent': 'ndsItDecodeMonsterEvents',
    'ITAttackEvent': 'ndsItDecodeAttackEvents', 'ITAttributes': 'the item manager', 'WPAttributes': 'ndsRelocNormalizeWeaponAttributes',
    'FTAttributes': 'ndsRelocNormalizeFighterAttributesFile', 'FTCommonPartContainer': 'ndsRelocNormalizeFighterCommonPartFlags',
    'FTTexturePart': 'ndsFTTexturePartByte', 'FTTexturePartContainer': 'ndsFTTexturePartByte', 'FTKirbyCopy': 'the KirbyMainMotion rows',
    'FTModelPart': "only Ness's bat and yo-yo have a flag, not to be coloured", 'FTSkeleton': 'not drawn from the file',
    'SYInterpDesc': 'ndsRelocSYInterpDescHeaderNative', 'MPGroundData': 'ndsRelocNormalizeGroundDataBounds',
    'MPGeometryData': 'the map geometry', 'MPVertexData': 'the map geometry', 'MPVertexLinks': 'the map geometry',
    'MPLineInfo': 'the map geometry', 'MPMapObjData': 'the map geometry', 'SC1PTrainingModeSprites': 'ndsSC1PTrainingModeSwapPositions',
    'SCExplainPhase': 'battleship_scexplain.c', 'FTKeyEvent': 'battleship_scexplain.c', 'Sprite': 'the sprites', 'Bitmap': 'the sprites',
    'MObjSub': 'the materials', 'Vtx': 'the renderer', 'u16': 'animations, palettes and map lines', 'u8': 'pictures and padding',
}
# Nothing smaller than a word in these.
WHOLE = {'u32', 's32', 'f32', 'Gfx', 'ftMotionCommand', 'AObjEvent32', 'DObjDLLink', 'DObjDesc', 'Vec3f', 'FTThrowHitDesc',
         'FTHiddenPart', 'FTSprites', 'FTThrownStatus', 'GRSectorDesc', 'FTSpecialColl', 'GRAttackColl'}


def definitions():
    """The types of all the data the decompilation's files define."""
    found = {}
    for path in sorted(DATA.glob('*.c')):
        text = re.sub(r'/\*.*?\*/', '', path.read_text(encoding='utf-8', errors='replace'), flags=re.S)
        for match in re.finditer(r'^(?:static |const )*(\w+)(\s*\*+)?\s+\w+\s*(?:\[[^=;]*\])?\s*(?:__attribute__\(\(.*?\)\)\s*)?=', text, re.M):
            if match[2] is None:
                found.setdefault(match[1], path.name)
    return found


def rows(name, file):
    text = (DATA / file).read_text(encoding='utf-8')
    body = re.search(r'\b' + name + r'\s*\[[^\]]*\]\s*=\s*\{(.*?)\n\};', text, re.S)[1]
    return [[part.strip() for part in row.split(',') if part.strip()] for row in re.findall(r'\{([^{}]*)\}', re.sub(r'/\*.*?\*/', '', body, flags=re.S))]


def run(code):
    with tempfile.TemporaryDirectory() as folder:
        source, exe = Path(folder) / 'turned.c', Path(folder) / 'turned.exe'
        source.write_text(code, encoding='utf-8')
        built = subprocess.run(['gcc', '-std=gnu11', '-Wall', str(source), '-o', str(exe)], capture_output=True, text=True)
        assert built.returncode == 0, built.stderr[:3000]
        ran = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
        assert ran.returncode == 0, ran.stdout


TYPES = '''
#include <stdint.h>
#include <stdio.h>
typedef uint8_t u8; typedef uint16_t u16; typedef int16_t s16; typedef uint32_t u32, ub32; typedef int32_t s32;
'''


class TurnedFieldTests(unittest.TestCase):
    def test_falcon_dive_holds_everybody_where_the_source_does(self):
        table = rows('dCaptainMainMotion_0x0000', '235_CaptainMainMotion.c')
        self.assertEqual(len(table), 27)
        turned = re.search(r'typedef struct NdsVec2hTurned\n\{.*?\} NdsVec2hTurned;', DIVE, re.S)[0]
        self.assertIn('#define Vec2h NdsVec2hTurned\n#include "../../decomp/BattleShip-main/decomp/src/ft/ftcommon/ftcommoncapturecaptain.c"', DIVE)
        run(TYPES + turned + '''
static const s16 source[][2] = { %s };
int main(void)
{
    u32 i, bad = 0;
    for (i = 0; i < sizeof(source) / sizeof(source[0]); i++)
    {
        const u32 word = ((u32)(u16)source[i][0] << 16) | (u16)source[i][1];
        const NdsVec2hTurned *pair = (const NdsVec2hTurned *)&word;
        if (pair->x != source[i][0] || pair->y != source[i][1]) { printf("fighter %%u\\n", i); bad = 1; }
    }
    return (int)bad;
}
''' % ','.join('{' + ','.join(row) + '}' for row in table))

    def test_the_doors_monsters_hit_as_in_the_source(self):
        event = re.search(r'typedef struct ITMonsterEvent \{.*?\} ITMonsterEvent;', HEADER, re.S)[0]
        for name in ('Porygon', 'Fushigibana'):
            table = rows(f'dGRYamabukiMap_{name}_HitParties', '264_GRYamabukiMap.c')
            self.assertEqual([len(row) for row in table], [11, 11])
            numbers = [[int(value, 0) for value in row[:10]] + [77 + at] for at, row in enumerate(table)]    # the sound by any number
            run(TYPES + event + function(ITEMS, 'ndsItSignExtend') + function(ITEMS, 'ndsItDecodeMonsterEvents') + '''
static const s32 source[2][11] = { %s };
int main(void)
{
    u32 words[18], i; ITMonsterEvent out[2];
    for (i = 0; i < 2; i++)
    {
        const s32 *s = source[i]; u32 *w = &words[9 * i];
        w[0] = ((u32)s[0] << 24) | (((u32)s[1] & 0x3ffu) << 14) | ((u32)s[2] << 6); w[1] = (u32)s[3] << 16;
        w[2] = (u32)s[4]; w[3] = (u32)s[5]; w[4] = (u32)s[6]; w[5] = (u32)s[7]; w[6] = (u32)s[8] << 31; w[7] = (u32)s[9]; w[8] = (u32)s[10] << 16;
    }
    ndsItDecodeMonsterEvents(words, out);
    for (i = 0; i < 2; i++)
    {
        const s32 got[11] = { out[i].timer, out[i].angle, (s32)out[i].damage, out[i].size, (s32)out[i].knockback_scale, (s32)out[i].knockback_weight,
                              (s32)out[i].knockback_base, out[i].element, (s32)out[i].can_setoff, out[i].shield_damage, out[i].fgm_id };
        u32 k;
        for (k = 0; k < 11; k++) if (got[k] != source[i][k]) { printf("row %%u field %%u: %%d\\n", i, k, got[k]); return 1; }
    }
    return 0;
}
''' % ','.join('{' + ','.join(map(str, row)) + '}' for row in numbers))

    def test_nothing_new_with_small_fields(self):
        found = definitions()
        self.assertGreater(len(found), 30)
        self.assertEqual({name: file for name, file in found.items() if name not in CHECKED and name not in WHOLE}, {})


if __name__ == '__main__':
    unittest.main()
