"""src/nds/net/nds_net_session.c on the host: consoles that load at different speeds get
into step ("In step" there).

A small model of the battle loop around the game's own ndsNetLeadNote: a gate a VBlank,
each console's VBlanks at a moment of their own, a wait of less than a VBlank covered
by the frame queue, a longer one a picture late, a held picture a VBlank on everything
behind it. Without the holds the model shows what two linked consoles did on 2026-12-23:
the one that is first waits at nearly every gate. With them it waits at none after the
first second and a half, one lost packet costs nobody a wait, consoles that are in step
leave each other alone, and one that stumbles all the time is followed."""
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
HEADER = ROOT / 'include/nds/nds_net_session.h'
NAMES = ('ndsNetLeadBegin', 'ndsNetLeadNote', 'ndsNetBattleHold')

STUB = r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint32_t u32;
static u32 sNetTick, gNdsNetLocalPort, gNdsNetHumanMask;
'''

MAIN = r'''
#define GATES 4000u
#define DELAY NDS_NET_DELAY_LEAST
static double unit(void) { return rand() / (RAND_MAX + 1.0); }
typedef struct { u32 peer[NDS_NET_PORTS], least, gates, hold, holds; } Session;
typedef struct {
    double due, at;             /* the next gate by the pictures' schedule; when it really began */
    u32 tick, waiting, late_waits, shift, shift_in, holds_late;
    Session s;
} Console;
static Console c[NDS_NET_PORTS];
/* came[to][from][tick]: when the packet that `from` sent at its gate `tick` (or again while it waited) reached `to`. */
static double came[NDS_NET_PORTS][NDS_NET_PORTS][GATES + 8u];
static void put(u32 i) { memcpy(sNetPeerTick, c[i].s.peer, sizeof(sNetPeerTick)); sNetLeadLeast = c[i].s.least; sNetLeadGates = c[i].s.gates; sNetHold = c[i].s.hold; gNdsNetHolds = c[i].s.holds; gNdsNetLocalPort = i; sNetTick = c[i].tick; }
static void get(u32 i) { memcpy(c[i].s.peer, sNetPeerTick, sizeof(sNetPeerTick)); c[i].s.least = sNetLeadLeast; c[i].s.gates = sNetLeadGates; c[i].s.hold = sNetHold; c[i].s.holds = gNdsNetHolds; }
typedef struct { u32 consoles, holds, stumble; double loss, spread; } Setup;
/* Runs GATES ticks. */
static void play(const Setup *w)
{
    const double never = 1e18, link = 0.1;
    u32 i, j, n = w->consoles;
    gNdsNetHumanMask = (1u << n) - 1u;
    memset(c, 0, sizeof(c));
    for (i = 0u; i < n; i++) { c[i].due = unit() * w->spread; ndsNetLeadBegin(); get(i); for (j = 0u; j < n; j++) for (u32 t = 0u; t < GATES + 8u; t++) came[i][j][t] = never; }
    for (;;) {
        double when = never; u32 who = 0u, done = 1u;
        /* The next thing that happens: a gate begins, or a waiting console looks again at its VBlank. */
        for (i = 0u; i < n; i++) if (c[i].tick < GATES) { done = 0u; if (c[i].waiting && c[i].at + 0.05 < when) { when = c[i].at + 0.05; who = i; } if (!c[i].waiting && c[i].due < when) { when = c[i].due; who = i; } }
        if (done) return;
        Console *const a = &c[who];
        if (!a->waiting) {
            a->at = when;
            put(who);
            for (j = 0u; j < n; j++) if (j != who) for (u32 t = sNetPeerTick[j]; t < GATES + 8u && t <= a->tick + DELAY; t++) if (came[who][j][t] <= when) sNetPeerTick[j] = t;
            ndsNetLeadNote();
            if (ndsNetBattleHold() != 0u && w->holds != 0u) { a->shift = 1u; a->shift_in = 2u; if (a->tick > 200u) a->holds_late++; }
            get(who);
            for (i = 0u; i < n; i++) if (i != who && unit() >= w->loss) came[i][who][a->tick] = when + link;
        } else a->at = when;
        /* Tick `t` needs the others' records of it: they went out at their gate t - DELAY, and with every packet since. */
        u32 ready = 1u;
        for (j = 0u; j < n && a->tick >= DELAY; j++) if (j != who) { u32 here = 0u; for (u32 t = a->tick - DELAY; t < GATES + 8u && t <= a->tick + DELAY + 1u; t++) if (came[who][j][t] <= a->at) here = 1u; ready &= here; }
        if (!ready) {
            if (!a->waiting) { a->waiting = 1u; if (a->tick > 100u) a->late_waits++; }
            /* It says again where it is, once a VBlank (twenty looks). */
            if (unit() < 0.05) for (i = 0u; i < n; i++) if (i != who && unit() >= w->loss && came[i][who][a->tick] > a->at + link) came[i][who][a->tick] = a->at + link;
            continue;
        }
        a->waiting = 0u;
        a->tick++;
        if (a->at - a->due > 0.9) a->due += (double)(u32)(a->at - a->due + 0.1);    /* the queue ran dry: a picture late */
        a->due += 1.0;
        if (a->shift != 0u && --a->shift_in == 0u) { a->due += 1.0; a->shift = 0u; }
        if (w->stumble != 0u && who == 0u && a->tick % w->stumble == 0u) a->due += 1.0;
    }
}
int main(void)
{
    u32 k, i, n;
    double worst = 0.0;
    srand(3);
    for (n = 2u; n <= NDS_NET_PORTS; n++) for (k = 0u; k < 40u; k++) {
        Setup w = { n, 0u, 0u, 0.0, 40.0 };
        u32 most = 0u;
        play(&w);
        for (i = 0u; i < n; i++) if (c[i].late_waits > most) most = c[i].late_waits;
        /* As it was: whoever was first waits for good (but for a start within two ticks of the others). */
        if (most > (GATES * 8u) / 10u) worst += 1.0;
        w.holds = 1u; play(&w);
        for (i = 0u; i < n; i++) if (c[i].late_waits != 0u || c[i].s.holds > 4u || c[i].holds_late != 0u) { printf("%u consoles, clean link: console %u waited %u times behind tick 100, %u holds, %u of them late\n", n, i, c[i].late_waits, c[i].s.holds, c[i].holds_late); return 1; }
        w.loss = 0.03; play(&w);
        for (i = 0u; i < n; i++) if (c[i].late_waits > GATES / 50u || c[i].s.holds > 12u) { printf("%u consoles, 3%% lost: console %u waited %u times, %u holds\n", n, i, c[i].late_waits, c[i].s.holds); return 1; }
        w.loss = 0.0; w.stumble = 60u; play(&w);
        for (i = 0u; i < n; i++) if (c[i].late_waits > GATES / 4u) { printf("%u consoles, one stumbles: console %u waited %u times, %u holds\n", n, i, c[i].late_waits, c[i].s.holds); return 1; }
    }
    if (worst < 100.0) { printf("the model does not show the fault: %g of 120\n", worst); return 1; }
    printf("ok, without holds the first one waited for good in %g of 120\n", worst);
    return 0;
}
'''


def program(text):
    defines = [re.sub(r'/\*.*$', '', re.search(rf'^#define {name}\b.*$', HEADER.read_text(encoding='utf-8'), re.M)[0])
               for name in ('NDS_NET_PORTS', 'NDS_NET_DELAY_LEAST')]
    defines += [re.sub(r'/\*.*$', '', line) for line in re.findall(r'^#define NDS_NET_LEAD_\w+\b.*$', text, re.M)]
    state = [re.sub(r'\s*/\*.*$', '', line) for line in
             re.findall(r'^(?:static u32 (?:sNetPeerTick\[NDS_NET_PORTS\]|sNetLead\w+|sNetHold)|volatile u32 gNdsNetHolds);.*$', text, re.M)]
    assert len(state) == 5, state
    return '\n'.join([STUB, *defines, *state, *(function(text, n) for n in NAMES), MAIN])


class NetInStepTests(unittest.TestCase):
    def test_the_first_console_stops_waiting(self):
        with tempfile.TemporaryDirectory() as folder:
            source, exe = Path(folder) / 'step.c', Path(folder) / 'step.exe'
            source.write_text(program(SESSION.read_text(encoding='utf-8')), encoding='utf-8')
            built = subprocess.run(['gcc', '-std=gnu11', '-O2', '-Wall', '-Wno-unused', str(source), '-o', str(exe)],
                                   capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stderr[:3000])
            ran = subprocess.run([str(exe)], capture_output=True, text=True, timeout=300)
            self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr[:1000])


if __name__ == '__main__':
    unittest.main()
