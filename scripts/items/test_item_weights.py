"""How often a stage gives which item: the port reads every weight the source has (2026-12-23).

The weights are bytes in the stage's file, and the loader turns that file word by word. Read in
order, crates, barrels, capsules and eggs had each other's weights, and so had every four kinds
after them: no stage ever gave a crate, and all gave the egg that the source gives nowhere."""
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/menus'))
from source_test_helpers import function

CORE = (ROOT / 'src/import/battleship_item_link_core.c').read_text(encoding='utf-8')
MAPS = ROOT / 'decomp/BattleShip-main/decomp/src/relocData'
KINDS = 20


def source_weights():
    """Of each map that has some, by its file's name."""
    found = {}
    for path in sorted(MAPS.glob('*_GR*Map.c')):
        text = re.sub(r'/\*.*?\*/|//[^\n]*', '', path.read_text(encoding='utf-8', errors='replace'), flags=re.S)
        table = re.search(r'(?:MPItemWeights|u8)\s+(\w*[Ii]tem\w*)\s*(?:\[[^\]]*\])?\s*=\s*\{(.*?)\};', text, re.S)
        if table:
            values = [int(value, 0) for value in re.findall(r'0x[0-9a-fA-F]+|\d+', table[2])]
            if len(values) == KINDS:
                found[path.stem] = values
    return found


class ItemWeightTests(unittest.TestCase):
    def test_every_stage(self):
        stages = source_weights()
        self.assertGreaterEqual(len(stages), 9, sorted(stages))
        rows = ''.join('{' + ','.join(map(str, values)) + '},' for values in stages.values())
        code = '''
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint8_t u8; typedef uint32_t u32; typedef int32_t s32; typedef struct MPItemWeights MPItemWeights;
''' + function(CORE, 'ndsItItemWeight') + '''
static const u8 source[][%d] = { %s };
int main(void)
{
    u32 stage, kind, bad = 0;
    for (stage = 0; stage < sizeof(source) / sizeof(source[0]); stage++)
    {
        u32 words[%d];                              /* the file's, as the loader leaves them */
        for (kind = 0; kind < %d; kind += 4)
            words[kind / 4] = ((u32)source[stage][kind] << 24) | ((u32)source[stage][kind + 1] << 16) |
                              ((u32)source[stage][kind + 2] << 8) | source[stage][kind + 3];
        for (kind = 0; kind < %d; kind++)
            if (ndsItItemWeight((const MPItemWeights *)words, (s32)kind) != source[stage][kind]) { printf("map %%u kind %%u\\n", stage, kind); bad = 1; }
    }
    return (int)bad;
}
''' % (KINDS, rows, KINDS // 4, KINDS, KINDS)
        with tempfile.TemporaryDirectory() as folder:
            source, exe = Path(folder) / 'weights.c', Path(folder) / 'weights.exe'
            source.write_text(code, encoding='utf-8')
            built = subprocess.run(['gcc', '-std=gnu11', '-Wall', str(source), '-o', str(exe)], capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stderr[:2000])
            ran = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
            self.assertEqual(ran.returncode, 0, ran.stdout)

    def test_the_versus_stages_give_crates_and_no_eggs(self):
        """What a player would see of it; kinds 0 and 3 (it/itdef.h)."""
        for name, values in source_weights().items():
            if int(name.split('_')[0]) <= 265:
                self.assertGreater(values[0], 0, name)
                self.assertEqual(values[3], 0, name)

    def test_nobody_else_reads_them(self):
        code = re.sub(r'/\*.*?\*/', '', CORE, flags=re.S)
        self.assertEqual(len(re.findall(r'item_weights\b', code)), len(re.findall(r'gMPCollisionGroundData->item_weights\b', code)))
        self.assertNotIn('->values[', code)


if __name__ == '__main__':
    unittest.main()
