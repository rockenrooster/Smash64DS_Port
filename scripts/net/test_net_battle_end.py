"""src/nds/net/nds_net_session.c on the host: two to four consoles end a wireless match.

Each runs the game's own ndsNetBattleEnd in a thread, a VBlank at a time, on a radio
that loses packets. A console is deaf, mute, or all of them are, for up to two seconds
at any moment around the end: the match still counts everywhere. Without one the end
takes no longer than it has to; a console whose battle ended differently, or that is
gone, still ends it as NO CONTEST; and "I have everybody's" from the battle before a
sudden death counts for nothing."""
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/menus'))
from source_test_helpers import function

SESSION = ROOT / 'src/nds/net/nds_net_session.c'
HEADERS = [ROOT / 'src/nds/net/nds_net_internal.h', *sorted((ROOT / 'include/nds').glob('nds_net*.h'))]
INLINE = ('ndsNetGet32', 'ndsNetPut32', 'ndsNetHeaderWrite', 'ndsNetHeaderRead')
NAMES = ('ndsNetHeader', 'ndsNetStoreRecord', 'ndsNetSendInput', 'ndsNetCompareDigest',
         'ndsNetHandleInput', 'ndsNetPump', 'ndsNetBattleEnd')
DEFINES = ('NDS_NET_HDR_BYTES', 'NDS_NET_KIND_INPUT', 'NDS_NET_KIND_LEAVE', 'NDS_NET_PROTO_VERSION',
           'NDS_NET_PORTS', 'NDS_NET_SESSION_RUNNING', 'NDS_NET_MAX_PAYLOAD')

STUB = r'''
#include <assert.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint8_t u8; typedef int8_t s8; typedef uint16_t u16; typedef int16_t s16; typedef uint32_t u32; typedef int32_t s32;
#define FALSE 0
#define NDS_NET_OK 0
#define NDS_FREEZE_DIAGNOSTICS_NET_WAIT() ((void)0)
#define ndsNetUiLine(...) ((void)0)
#define ndsControllerPlaybackSetEnabled(on) ((void)0)
#define ndsHostBattleTickOverdue() 0u
#define ndsNetDelayHeard(...) ((void)0)
#define ndsNetHandleLeave(...) ((void)0)
'''

# The radio: what a console sends in a VBlank is with the others in the next one.
RADIO = r'''
#define CONSOLES 4u
#define BOX 1024u
typedef struct { u8 bytes[NDS_NET_MAX_PAYLOAD]; u32 len; } Packet;
static struct { Packet p[BOX]; u32 first, count; } inbox[CONSOLES];
static Packet outbox[CONSOLES][4]; static u32 sent[CONSOLES];
static u32 consoles, now, waiting, round_no, finished; static volatile u32 over;
static struct { u32 from, until, console, kind; } drop;     /* kind 0 deaf, 1 mute, 2 all */
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t turn = PTHREAD_COND_INITIALIZER;
static _Thread_local u32 me;
static u32 lost(u32 from, u32 to)
{
    return (now >= drop.from) && (now < drop.until) &&
        ((drop.kind == 2u) || ((drop.kind == 0u) ? (to == drop.console) : (from == drop.console)));
}
static void deliver(void)
{
    for (u32 s = 0u; s < consoles; s++) {
        for (u32 k = 0u; k < sent[s]; k++) for (u32 r = 0u; r < consoles; r++) if (r != s && !lost(s, r) && inbox[r].count < BOX)
            inbox[r].p[(inbox[r].first + inbox[r].count++) % BOX] = outbox[s][k];
        sent[s] = 0u;
    }
    now++;
}
static void swiWaitForVBlank(void)
{
    pthread_mutex_lock(&lock);
    if (++waiting == consoles) { waiting = 0u; deliver(); over = (finished == consoles); round_no++; pthread_cond_broadcast(&turn); }
    else { const u32 r = round_no; while (r == round_no) pthread_cond_wait(&turn, &lock); }
    pthread_mutex_unlock(&lock);
}
static int ndsNetLinkSendPacket(const void *data, u32 len)
{
    assert(sent[me] < 4u && len <= NDS_NET_MAX_PAYLOAD);
    memcpy(outbox[me][sent[me]].bytes, data, len); outbox[me][sent[me]++].len = len; return NDS_NET_OK;
}
static u32 ndsNetLinkRecvPacket(u8 *src, void *buffer, u32 capacity)
{
    (void)src;
    if (inbox[me].count == 0u) return 0u;
    const Packet *const p = &inbox[me].p[inbox[me].first]; const u32 len = p->len;
    assert(len <= capacity); memcpy(buffer, p->bytes, len);
    inbox[me].first = (inbox[me].first + 1u) % BOX; inbox[me].count--; return len;
}
static struct { u32 arrive, digest, gone, aborted, desync, took; } at[CONSOLES];
static u32 ndsNetDigest(void) { return at[me].digest; }
static void ndsNetLockstepAbort(void);
'''

MAIN = r'''
static void ndsNetLockstepAbort(void) { at[me].aborted = 1u; }
#define LAST_TICK 4086u
static void *console(void *arg)
{
    const u32 pair = LAST_TICK >> 1;
    me = (u32)(uintptr_t)arg;
    gNdsNetSessionState = NDS_NET_SESSION_RUNNING; gNdsNetLocalPort = me; gNdsNetHumanMask = (1u << consoles) - 1u;
    gNdsNetDesyncBatch = 0xFFFFFFFFu; sNetTick = LAST_TICK;
    for (u32 p = 0u; p < NDS_NET_PORTS; p++) { sNetHave[p] = LAST_TICK + 2u; sNetPeerHaveMine[p] = LAST_TICK + 2u; sNetCompared[p] = pair; }
    sNetLastDigestPair = pair - 1u; sNetDigests[(pair - 1u) & (NDS_NET_DIGEST_RING - 1u)] = 77u;
    /* The match's last ticks: this console is a moment behind the first. */
    for (u32 i = 0u; i < at[me].arrive; i++) { ndsNetPump(); ndsNetSendInput(); swiWaitForVBlank(); }
    if (at[me].gone == 0u) { const u32 from = now; ndsNetBattleEnd(); at[me].took = now - from; at[me].desync = gNdsNetDesyncs; }
    /* The others still need their VBlanks: all leave after the same one. */
    pthread_mutex_lock(&lock); finished++; pthread_mutex_unlock(&lock);
    while (over == 0u) swiWaitForVBlank();
    return NULL;
}
'''

RUNS = r'''
static void play(u32 n)
{
    pthread_t t[CONSOLES];
    consoles = n; now = waiting = finished = over = 0u; memset(inbox, 0, sizeof(inbox)); memset(sent, 0, sizeof(sent));
    for (u32 i = 0u; i < n; i++) { at[i].aborted = at[i].desync = at[i].took = 0u; }
    for (u32 i = 0u; i < n; i++) assert(pthread_create(&t[i], NULL, console, (void *)(uintptr_t)i) == 0);
    for (u32 i = 0u; i < n; i++) pthread_join(t[i], NULL);
}
static void quiet(void) { memset(&drop, 0, sizeof(drop)); memset(at, 0, sizeof(at)); for (u32 i = 0u; i < CONSOLES; i++) at[i].digest = 0x1234u; }
int main(void)
{
    static const u32 lengths[] = { 6u, 13u, 30u, 60u, 100u };
    u32 runs = 0u;

    srand(5);
    for (u32 n = 2u; n <= CONSOLES; n++) {
        for (u32 k = 0u; k < 12u; k++) {                    /* a clean link: a quarter of a second */
            quiet(); for (u32 i = 0u; i < n; i++) at[i].arrive = (u32)rand() % 4u;
            play(n); runs++;
            for (u32 i = 0u; i < n; i++) if (at[i].aborted || at[i].desync || at[i].took > 24u) { printf("clean %u consoles: console %u aborted %u took %u\n", n, i, at[i].aborted, at[i].took); return 1; }
        }
        for (u32 l = 0u; l < sizeof(lengths) / sizeof(lengths[0]); l++) for (u32 from = 0u; from <= 24u; from += 2u) for (u32 kind = 0u; kind < 3u; kind++) {
            quiet(); for (u32 i = 0u; i < n; i++) at[i].arrive = (u32)rand() % 4u;
            drop.from = from; drop.until = from + lengths[l]; drop.kind = kind; drop.console = (u32)rand() % n;
            play(n); runs++;
            for (u32 i = 0u; i < n; i++) if (at[i].aborted || at[i].desync) {
                printf("%u consoles, dropout of %u VBlanks from %u, kind %u on %u: console %u ended the match\n", n, lengths[l], from, kind, drop.console, i); return 1; }
        }
        quiet(); at[n - 1u].digest = 0x4321u; play(n); runs++;     /* another ending: nobody publishes a winner */
        for (u32 i = 0u; i < n; i++) if (at[i].aborted == 0u || at[i].desync == 0u) { printf("a differing end passed at console %u of %u\n", i, n); return 1; }
        quiet(); at[n - 1u].gone = 1u; play(n); runs++;            /* gone: nor without it */
        for (u32 i = 0u; i + 1u < n; i++) if (at[i].aborted == 0u || at[i].took > 200u) { printf("console %u of %u did not miss the one that is gone (%u)\n", i, n, at[i].took); return 1; }
    }
    /* "I have everybody's" of an earlier battle: its digest is another one. */
    quiet(); consoles = 1u; me = 0u;
    { u8 b[64] = { 0 }; ndsNetHeaderWrite(b, NDS_NET_KIND_INPUT, 0u); b[8] = 1u; b[9] = NDS_NET_COUNT_DONE; ndsNetPut32(b + 32, LAST_TICK >> 1); ndsNetPut32(b + 36, 0x999u);
      gNdsNetLocalPort = 0u; gNdsNetHumanMask = 3u; ndsNetHandleInput(b, 40u);
      assert(gNdsNetPacketsBad == 0u && sNetPeerDonePair[1] == (LAST_TICK >> 1) + 1u && sNetPeerDoneDigest[1] == 0x999u); }
    printf("ok %u\n", runs);
    return 0;
}
'''


def program(text):
    headers = '\n'.join(p.read_text(encoding='utf-8') for p in HEADERS)
    internal = HEADERS[0].read_text(encoding='utf-8')
    defines = []
    for name in DEFINES:
        found = re.search(rf'^#define {name}\b.*$', headers, re.M)
        defines.append(re.sub(r'/\*.*$', '', found[0]))
    defines += [re.sub(r'/\*.*$', '', line) for line in
                re.findall(r'^#define NDS_NET_(?:RING_TICKS|INPUT_MAX|DIGEST_RING|TERMINAL_\w+|COUNT_\w+)\b.*$', text, re.M)]
    # Every console has its own copy of the session's variables.
    state = [re.sub(r'^(?:static )?', 'static _Thread_local ', re.sub(r'\s*/\*.*$', '', line)) for line in
             re.findall(r'^(?:static|volatile) (?:volatile )?u32 (?:sNet|gNdsNet(?!Delay))\w+(?:\[\w+\])*(?: = \w+)?;.*$', text, re.M)]
    return '\n'.join([STUB, *defines, *state, RADIO, *(function(internal, n) for n in INLINE),
                      *(function(text, n) for n in NAMES),
                      MAIN, RUNS])


def run(text):
    with tempfile.TemporaryDirectory() as folder:
        source, exe = Path(folder) / 'end.c', Path(folder) / 'end.exe'
        source.write_text(program(text), encoding='utf-8')
        built = subprocess.run(['gcc', '-std=gnu11', '-O1', '-Wall', '-Wno-unused', str(source), '-o', str(exe), '-pthread'],
                               capture_output=True, text=True)
        if built.returncode:
            return built.returncode, built.stderr[:4000]
        ran = subprocess.run([str(exe)], capture_output=True, text=True, timeout=300)
        return ran.returncode, (ran.stdout + ran.stderr).strip()


class NetBattleEndTests(unittest.TestCase):
    def test_a_dropout_at_the_end_costs_no_match(self):
        code, said = run(SESSION.read_text(encoding='utf-8'))
        self.assertEqual(code, 0, said)
        self.assertRegex(said, r'^ok \d+$')


if __name__ == '__main__':
    unittest.main()
