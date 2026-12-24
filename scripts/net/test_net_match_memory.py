"""All consoles of a wireless match give it the same memory (2026-12-24).

The heap is what libc has left as the game starts, and that goes by the card: the map of the
ROM's pieces, the file system. Consoles whose heaps differ end their match at the first digest
("The consoles' setups differ"), so two DS with different cards could not play together. No
emulator showed it, since linked consoles have one card there. Each console says how much it has
as it joins, and START tells the least."""
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/menus'))
from source_test_helpers import function

LOBBY = (ROOT / 'src/nds/net/nds_net_lobby.c').read_text(encoding='utf-8')
SESSION = (ROOT / 'src/nds/net/nds_net_session.c').read_text(encoding='utf-8')
INTERNAL = (ROOT / 'src/nds/net/nds_net_internal.h').read_text(encoding='utf-8')
BATTLE = (ROOT / 'src/import/battleship_scvsbattle.c').read_text(encoding='utf-8')

STUB = r'''
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint32_t u32; typedef uint16_t u16; typedef uint8_t u8;
#define NDS_NET_ARENA_SHIFT 8u
#define NDS_NET_SESSION_OFF 0u
#define NDS_NET_SESSION_RUNNING 2u
static u32 gNdsNetSessionState, sNetArenaUnits;
'''
MAIN = r'''
int main(void)
{
    /* A play ROM's heap, one with a card in 300 pieces, one of a DSi with two cards. */
    static const u32 have[] = { 0xcde00u, 0xcd000u, 0xbde00u };
    u8 bytes[2]; u32 least = have[0] >> NDS_NET_ARENA_SHIFT, i, bad = 0u;
    for (i = 1u; i < 3u; i++) if ((have[i] >> NDS_NET_ARENA_SHIFT) < least) least = have[i] >> NDS_NET_ARENA_SHIFT;
    ndsNetPut16(bytes, least);
    for (i = 0u; i < 3u; i++)
    {
        gNdsNetSessionState = NDS_NET_SESSION_RUNNING;
        ndsNetLockstepSetArena(ndsNetGet16(bytes));
        if (ndsNetBattleArenaBytes(have[i]) != 0xbde00u) bad |= 1u;
        gNdsNetSessionState = NDS_NET_SESSION_OFF;      /* a match of one's own keeps all */
        if (ndsNetBattleArenaBytes(have[i]) != have[i]) bad |= 2u;
    }
    gNdsNetSessionState = NDS_NET_SESSION_RUNNING;
    ndsNetLockstepSetArena(have[0] >> NDS_NET_ARENA_SHIFT);     /* nobody has less: nothing changes */
    if (ndsNetBattleArenaBytes(have[0]) != have[0]) bad |= 4u;
    printf("%u\n", bad);
    return (int)bad;
}
'''


class NetMatchMemoryTests(unittest.TestCase):
    def test_every_console_takes_the_least(self):
        code = STUB + ''.join(re.search(r'static inline \w+ %s\(.*?\n}\n' % n, INTERNAL, re.S).group(0)
                              for n in ('ndsNetGet16', 'ndsNetPut16'))
        code += function(SESSION, 'ndsNetLockstepSetArena') + function(SESSION, 'ndsNetBattleArenaBytes') + MAIN
        with tempfile.TemporaryDirectory() as folder:
            source, exe = Path(folder) / 'memory.c', Path(folder) / 'memory.exe'
            source.write_text(code, encoding='utf-8')
            built = subprocess.run(['gcc', '-std=gnu11', '-Wall', str(source), '-o', str(exe)], capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stderr[:2000])
            ran = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
            self.assertEqual(ran.returncode, 0, ran.stdout)

    def test_what_is_said_is_heard(self):
        join, heard = function(LOBBY, 'ndsNetJoinSend'), function(LOBBY, 'ndsNetHostJoin')
        self.assertLess(join.index('memcpy(buf + n, sBuildId'), join.index('ndsNetPut16(buf + n, ndsNetArenaUnits())'))
        at = 'body + 4u + NDS_NET_NAME_LEN + NDS_NET_BUILD_ID_BYTES'
        self.assertIn('ndsNetGet16(\n            %s)' % at, heard)
        self.assertIn('len < 4u + NDS_NET_NAME_LEN + NDS_NET_BUILD_ID_BYTES + NDS_NET_ARENA_BYTES', heard)
        host, guest = function(LOBBY, 'ndsNetLobbyHostStartMatch'), function(LOBBY, 'ndsNetGuestStart')
        self.assertIn('if ((sMembers[p].active != 0u) && (sMembers[p].arena < arena))', host)
        self.assertIn('n += 12u + NDS_NET_DESC_BYTES;\n    ndsNetPut16(buf + n, arena);', host)
        self.assertIn('ndsNetGet16(body + 12u + NDS_NET_DESC_BYTES)', guest)
        self.assertIn('len < 8u + 4u + NDS_NET_DESC_BYTES + NDS_NET_ARENA_BYTES', guest)
        for text in (host, guest):
            self.assertLess(text.index('ndsNetLockstepConfigure('), text.index('ndsNetLockstepSetArena('))

    def test_the_battle_takes_it(self):
        self.assertIn('ndsNetBattleArenaBytes((u32)ndsTaskmanArenaSize())', function(BATTLE, 'ndsSCVSBattleManagerFuncUpdate'))


if __name__ == '__main__':
    unittest.main()
