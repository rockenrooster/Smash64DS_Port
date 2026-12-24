"""A wireless match starts only when every player in the room has a fighter (2026-12-23).

START's thirty tics on the host's character select went on taking in what the others did: a
fighter put back, or a player who had just joined. The match then had a player without a fighter,
and every console in the room crashed while it loaded (four linked consoles with lost packets, one
start in three)."""
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/menus'))
from source_test_helpers import function

LOBBY = (ROOT / 'src/nds/net/nds_net_lobby.c').read_text(encoding='utf-8')
SELECT = (ROOT / 'src/nds/nds_menu_shell_css_modes.c').read_text(encoding='utf-8')

STUB = r'''
#include <stdint.h>
#include <stdio.h>
typedef uint32_t u32; typedef uint8_t u8;
#define NDS_NET_PORTS 4u
enum { nFTPlayerKindMan, nFTPlayerKindCom, nFTPlayerKindNot };
enum { nFTKindMario = 0, nFTKindNess = 11, nFTKindPlayableEnd = nFTKindNess, nFTKindMMario = 13, nFTKindNull = 28 };
typedef struct { u8 fkind, pkind; } NdsMatchFighterConfig;
typedef struct { NdsMatchFighterConfig fighters[4]; } NdsMatchConfig;
'''
MAIN = r'''
int main(void)
{
    static const struct { NdsMatchConfig cfg; u32 plays; } k[] = {
        { { { { 0, 0 }, { 6, 0 }, { 8, 1 }, { 11, 1 } } }, 1u },
        { { { { 0, 0 }, { 6, 0 }, { 28, 2 }, { 28, 2 } } }, 1u },      /* two seats are empty */
        { { { { 0, 0 }, { 6, 0 }, { 28, 0 }, { 6, 1 } } }, 0u },       /* the match that crashed */
        { { { { 28, 0 }, { 6, 0 }, { 28, 2 }, { 28, 2 } } }, 0u },
        { { { { 0, 0 }, { 6, 0 }, { 28, 1 }, { 28, 2 } } }, 0u },
        { { { { 0, 0 }, { 13, 0 }, { 28, 2 }, { 28, 2 } } }, 0u },     /* no fighter a match has */
    };
    u32 i, bad = 0u;
    for (i = 0u; i < sizeof(k) / sizeof(k[0]); i++) if (ndsNetConfigPlayable(&k[i].cfg) != k[i].plays) { printf("match %u\n", i); bad = 1u; }
    return (int)bad;
}
'''


class NetStartReadyTests(unittest.TestCase):
    def test_a_player_without_a_fighter(self):
        with tempfile.TemporaryDirectory() as folder:
            source, exe = Path(folder) / 'ready.c', Path(folder) / 'ready.exe'
            source.write_text(STUB + function(LOBBY, 'ndsNetConfigPlayable') + MAIN, encoding='utf-8')
            built = subprocess.run(['gcc', '-std=gnu11', '-Wall', str(source), '-o', str(exe)], capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stderr[:2000])
            ran = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
            self.assertEqual(ran.returncode, 0, ran.stdout)

    def test_nobody_offers_or_takes_such_a_match(self):
        host, guest = function(LOBBY, 'ndsNetLobbyHostStartMatch'), function(LOBBY, 'ndsNetGuestStart')
        self.assertLess(host.index('ndsNetConfigPlayable(&gNdsMatchConfig) == 0u'), host.index('ndsNetDescriptorWrite('))
        self.assertLess(guest.index('ndsNetConfigPlayable(&cfg) == 0u'), guest.index('gNdsMatchConfig = cfg;'))
        self.assertLess(guest.index('ndsNetConfigPlayable(&cfg) == 0u'), guest.index('sStartPending = 1u;'))

    def test_the_host_asks_again_until_the_scene_changes(self):
        update = function(SELECT, 'ndsMenuShellUpdateCss')
        wait = update[update.index('if (sCssStartWait != 0u)'):]
        wait = wait[:wait.index('ndsMenuShellCssCommit();')]
        # What the others did since START comes first, then the question, then the tic.
        self.assertLess(update.index('ndsMenuShellCssNetSync()'), update.index('if (sCssStartWait != 0u)'))
        self.assertLess(wait.index('(sCssNet != 0u) && (ndsMenuShellCssCheckReady() == FALSE)'), wait.index('sCssStartWait--;'))
        self.assertIn('sCssStartWait = 0u;', wait[:wait.index('sCssStartWait--;')])


if __name__ == '__main__':
    unittest.main()
