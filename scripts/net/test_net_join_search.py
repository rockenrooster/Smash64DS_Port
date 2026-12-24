"""A console that looks for a room says why it has not come in yet, and is not turned away for good
by a room that closed in the very moment it asked (2026-12-23).

The host sends no snapshot while it plays, so a guest who came during a match only read JOINING for
minutes; so did one with another build of the game, for ever. And a refusal because the host had
just gone to its stage select counted for the whole search: the room opened again and nobody
asked."""
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/menus'))
from source_test_helpers import function

LOBBY = (ROOT / 'src/nds/net/nds_net_lobby.c').read_text(encoding='utf-8')
HEADER = (ROOT / 'include/nds/nds_net_lobby.h').read_text(encoding='utf-8')
MENU = (ROOT / 'src/nds/nds_menu_shell_mode_vs.c').read_text(encoding='utf-8')


def defines(*names):
    """The headers' own numbers."""
    text = HEADER + LOBBY
    return ''.join(next(line for line in text.splitlines() if line.startswith(f'#define {name} ')) + '\n' for name in names)


STUB = r'''
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint32_t u32; typedef uint8_t u8;
#define NDS_NET_PORTS 4u
''' + defines('NDS_NET_NAME_LEN', 'NDS_NET_MAX_ROOMS', 'NDS_NET_PHASE_CSS', 'NDS_NET_PHASE_STAGE', 'NDS_NET_PHASE_MATCH',
              'NDS_NET_SEES_NOTHING', 'NDS_NET_SEES_OTHER', 'NDS_NET_SEES_FULL', 'NDS_NET_SEES_MATCH',
              'NDS_NET_SLOT_BYTES', 'NDS_NET_BUILD_ID_BYTES', 'NDS_NET_ROOM_EXPIRE') + r'''
typedef struct { uint32_t session; uint8_t host_mac[6], humans, phase, same_build; char name[NDS_NET_NAME_LEN + 1u]; } NdsNetRoom;
static NdsNetRoom sRooms[NDS_NET_MAX_ROOMS];
static u32 sRoomSeen[NDS_NET_MAX_ROOMS], sMatchHold, sOtherHold, sFrame;
static u8 sBuildId[NDS_NET_BUILD_ID_BYTES] = "MYBUILD";
'''
MAIN = r'''
static u8 body[256];
static void snapshot(u32 session, u32 phase, u32 mask, const char *build)
{
    static const u8 mac[6] = { 0, 9, 191, 1, 2, 3 };
    memset(body, 0, sizeof(body));
    body[2] = (u8)phase; body[4] = (u8)mask;
    memcpy(body + 16u + NDS_NET_PORTS * NDS_NET_SLOT_BYTES, build, NDS_NET_BUILD_ID_BYTES);
    ndsNetRoomSeen(mac, session, body);
}
#define MINE "MYBUILD"
#define THEIRS "OTHERS7"
static u32 bad;
static void is(const char *what, u32 want) { const u32 sees = ndsNetJoinSees(); if (sees != want) { printf("%s: %u, not %u\n", what, sees, want); bad = 1u; } }
int main(void)
{
    is("no room", NDS_NET_SEES_NOTHING);
    ndsNetRoomPlays(77u); is("a match of a room never seen", NDS_NET_SEES_MATCH);
    sMatchHold = 0u; is("its packets have stopped", NDS_NET_SEES_NOTHING);
    snapshot(5u, NDS_NET_PHASE_CSS, 0xFu, MINE); is("four players", NDS_NET_SEES_FULL);
    snapshot(5u, NDS_NET_PHASE_STAGE, 0x3u, MINE); is("the stage is being chosen", NDS_NET_SEES_MATCH);
    snapshot(5u, NDS_NET_PHASE_CSS, 0x3u, MINE); is("the room is open", NDS_NET_SEES_NOTHING);
    ndsNetRoomPlays(5u); is("it plays", NDS_NET_SEES_MATCH);
    if (sMatchHold != 0u) { puts("a listed room is no unknown one"); bad = 1u; }
    sFrame = 40u; ndsNetRoomPlays(5u);
    if (sRoomSeen[0] != 40u) { puts("a room that plays goes missing"); bad = 1u; }
    snapshot(6u, NDS_NET_PHASE_CSS, 0x1u, THEIRS); is("another build beside it", NDS_NET_SEES_MATCH);
    sRooms[0].session = 0u; is("another build alone", NDS_NET_SEES_OTHER);
    ndsNetRoomPlays(6u); is("another build plays", NDS_NET_SEES_OTHER);
    snapshot(7u, NDS_NET_PHASE_CSS, 0x7u, MINE); is("one place left", NDS_NET_SEES_NOTHING);
    sRooms[0].session = sRooms[1].session = 0u; sOtherHold = 1u; is("another protocol", NDS_NET_SEES_OTHER);
    return (int)bad;
}
'''


class NetJoinSearchTests(unittest.TestCase):
    def test_what_a_search_sees(self):
        with tempfile.TemporaryDirectory() as folder:
            source, exe = Path(folder) / 'search.c', Path(folder) / 'search.exe'
            source.write_text(STUB + ''.join(function(LOBBY, name) + '\n' for name in
                                             ('ndsNetPopCount', 'ndsNetJoinSees', 'ndsNetRoomSeen', 'ndsNetRoomPlays')) + MAIN, encoding='utf-8')
            built = subprocess.run(['gcc', '-std=gnu11', '-Wall', '-Wno-unused-variable', str(source), '-o', str(exe)], capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stderr[:3000])
            ran = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
            self.assertEqual(ran.returncode, 0, ran.stdout)

    def test_only_a_search_listens_to_the_matches(self):
        receive = function(LOBBY, 'ndsNetLobbyReceive')
        self.assertIn('if (sScanning != 0u && kind == NDS_NET_KIND_INPUT)', receive)
        # A guest who waits for the host's verdict still takes its lockstep packets for the start.
        self.assertIn('ndsNetGuestStartGo(); /* the host is already playing */', receive)
        reset = function(LOBBY, 'ndsNetLobbyReset')
        self.assertIn('sMatchHold = 0u;', reset)
        self.assertIn('sOtherHold = 0u;', reset)

    def test_a_room_that_closed_while_it_was_asked_is_asked_again(self):
        step = function(MENU, 'ndsMenuShellVsJoinStep')
        refused = step[step.index('if (answer < 0)'):step.index('count = ndsNetJoinRooms(')]
        self.assertIn('if ((answer == -3) &&', refused)       # only another build is final
        self.assertEqual(refused.count('sMenuVsJoinRefused[sMenuVsJoinRefusedCount++]'), 1)

    def test_the_caption_says_it(self):
        hint = function(MENU, 'ndsMenuShellVsHintSurface')
        for word in ('MATCH', 'FULL', 'OTHER'):
            self.assertIn(f'case NDS_NET_SEES_{word}:\n            return NDS_MN_UI_KIT_SURFACE_VS_NET_HINT_{word};', hint)


if __name__ == '__main__':
    unittest.main()
