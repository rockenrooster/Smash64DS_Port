"""src/nds/net/nds_net_session.c on the host: linked consoles in lockstep over a link that
loses packets, with the game's own rules for the input delay (ndsNetDelayHeard,
ndsNetDelayAdapt) and for staying in step (ndsNetLeadNote).

A small model of the battle loop, its time in VBlanks: a gate, the wait for the others'
records, a tick and its picture, one finished picture waiting in the queue, each console's
retraces at a moment of their own. A picture that is shown later than a retrace behind the
one before it is late: the only thing of all this a player sees."""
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
NAMES = ('ndsNetDelayNewRoom', 'ndsNetDelayBegin', 'ndsNetDelayHeard', 'ndsNetDelayAdapt',
         'ndsNetLeadBegin', 'ndsNetLeadNote', 'ndsNetBattleHold')

STUB = r'''
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint32_t u32;
static u32 sNetTick, gNdsNetLocalPort, gNdsNetHumanMask;
'''

MAIN = r'''
#define GATES 6000u
#define PACKETS 64u
#define TRANSIT 0.1

typedef struct {
    double come;
    u32 there, from, at, overdue, records, have[NDS_NET_PORTS];
} Packet;

typedef struct {
    double phase;                   /* of its retraces */
    double gate, look, resend, again, began;
    double shown;                   /* its last picture */
    u32 tick, waiting, held;
    u32 late, waits;                /* behind the first hundred ticks */
    double delays;
    Packet in[PACKETS];
    /* the session's own */
    u32 have[NDS_NET_PORTS], peer[NDS_NET_PORTS], least, gates, hold, holds, delay, rises;
    __typeof__(sNetDelay) d;
} Console;

typedef struct {
    u32 consoles, twice, holds, fixed, stumble;
    double loss, burst;             /* the share lost: packets, or stretches of `burst` */
    u32 loss_until;                 /* a tick; 0: to the end */
} Setup;

static Setup w;
static Console c[NDS_NET_PORTS];
static double bad_until[NDS_NET_PORTS][NDS_NET_PORTS], asked[NDS_NET_PORTS][NDS_NET_PORTS];

static double unit(void) { return rand() / (RAND_MAX + 1.0); }

static void put(const Console *a, u32 i)
{
    memcpy(sNetHave, a->have, sizeof(sNetHave));
    memcpy(sNetPeerTick, a->peer, sizeof(sNetPeerTick));
    sNetLeadLeast = a->least; sNetLeadGates = a->gates; sNetHold = a->hold; gNdsNetHolds = a->holds;
    gNdsNetDelay = a->delay; gNdsNetDelayRises = a->rises; sNetDelay = a->d;
    gNdsNetLocalPort = i; sNetTick = a->tick;
}

static void get(Console *a)
{
    memcpy(a->have, sNetHave, sizeof(sNetHave));
    memcpy(a->peer, sNetPeerTick, sizeof(sNetPeerTick));
    a->least = sNetLeadLeast; a->gates = sNetLeadGates; a->hold = sNetHold; a->holds = gNdsNetHolds;
    a->delay = gNdsNetDelay; a->rises = gNdsNetDelayRises; a->d = sNetDelay;
}

/* What a tick and its picture take: alike on every console, three in a hundred long. */
static double work(const Console *a, u32 i)
{
    return 0.8 + ((((a->tick * 2654435761u) >> 16) % 100u < 3u) ? 0.5 : 0.0) +
        (((w.stumble != 0u) && (i == 0u) && (a->tick % w.stumble == 0u)) ? 1.0 : 0.0);
}

static double retrace(const Console *a, double t) { return ceil(t - a->phase) + a->phase; }

static u32 lost(const Console *a, u32 i, u32 j, double now)
{
    double since, rate;

    if ((w.loss == 0.0) || ((w.loss_until != 0u) && (a->tick >= w.loss_until))) return 0u;
    if (w.burst == 0.0) return unit() < w.loss;
    if (now < bad_until[i][j]) return 1u;
    since = now - fmax(asked[i][j], bad_until[i][j]);
    rate = w.loss / ((1.0 - w.loss) * w.burst);
    asked[i][j] = now;
    if (unit() >= 1.0 - exp(-rate * since)) return 0u;
    bad_until[i][j] = now - (unit() * fmin(since, w.burst)) + w.burst;
    return now < bad_until[i][j];
}

static void send_packet(const Console *a, u32 i, double now)
{
    u32 j, k;

    for (j = 0u; j < w.consoles; j++)
    {
        Packet *p;

        if ((j == i) || (c[j].tick >= GATES) || (lost(a, i, j, now) != 0u)) continue;
        for (k = 0u; (k < PACKETS) && (c[j].in[k].there != 0u); k++) { }
        if (k == PACKETS) { printf("a console left %u packets lying\n", PACKETS); exit(1); }
        p = &c[j].in[k];
        p->there = 1u; p->come = now + TRANSIT; p->from = i; p->at = a->tick;
        p->records = sNetHave[i];
        p->overdue = ((now + work(a, i)) > (a->shown + 1.0 + a->held)) ? 1u : 0u;
        memcpy(p->have, sNetHave, sizeof(p->have));
    }
}

static void pump(Console *a, u32 i, double now)
{
    for (;;)
    {
        Packet *p = NULL;
        u32 k;

        for (k = 0u; k < PACKETS; k++)
            if ((a->in[k].there != 0u) && (a->in[k].come <= now) && ((p == NULL) || (a->in[k].come < p->come)))
                p = &a->in[k];
        if (p == NULL) return;
        p->there = 0u;
        if ((p->at > sNetPeerTick[p->from]) && (p->at <= sNetHave[i])) sNetPeerTick[p->from] = p->at;
        ndsNetDelayHeard(p->at, p->have[i], p->overdue);
        if (p->records > sNetHave[p->from]) sNetHave[p->from] = p->records;
    }
}

static u32 ready(u32 tick)
{
    u32 j;

    for (j = 0u; j < w.consoles; j++)
    {
        /* (One that is through its ticks still answers.) */
        if ((c[j].tick >= GATES) && (sNetHave[j] < c[j].have[j])) sNetHave[j] = c[j].have[j];
        if (sNetHave[j] <= tick) return 0u;
    }
    return 1u;
}

/* A match of GATES ticks; `room` new: the consoles know nothing of their link yet. */
static void match(u32 room)
{
    u32 i, j;

    gNdsNetHumanMask = (1u << w.consoles) - 1u;
    memset(bad_until, 0, sizeof(bad_until)); memset(asked, 0, sizeof(asked));
    for (i = 0u; i < w.consoles; i++)
    {
        Console *a = &c[i];
        const u32 delay = a->delay, rises = a->rises;

        memset(a, 0, sizeof(*a));
        gNdsNetDelay = delay; gNdsNetDelayRises = rises;
        if (room != 0u) ndsNetDelayNewRoom();
        ndsNetDelayBegin(); ndsNetLeadBegin();
        for (j = 0u; j < NDS_NET_PORTS; j++) sNetHave[j] = NDS_NET_DELAY_LEAST;
        get(a);
        a->phase = unit();
        a->gate = a->shown = retrace(a, unit() * 20.0);     /* they load at different speeds */
    }
    for (;;)
    {
        double now = 1e18;
        Console *a = NULL;
        u32 who = 0u;

        for (i = 0u; i < w.consoles; i++)
        {
            double next = (c[i].waiting != 0u) ? c[i].look : c[i].gate;

            if (c[i].tick >= GATES) continue;
            if ((c[i].again != 0.0) && (c[i].again < next)) next = c[i].again;
            if (next < now) { now = next; a = &c[i]; who = i; }
        }
        if (a == NULL) return;
        put(a, who);
        if ((a->again != 0.0) && (now >= a->again))
        {
            /* The packet behind the tick: it says the gate's tick, and has all of that one's. */
            a->tick--; send_packet(a, who, now); a->tick++;
            a->again = 0.0;
            continue;
        }
        if (a->waiting == 0u)
        {
            a->began = now;
            if (w.fixed != 0u) gNdsNetDelay = w.fixed; else ndsNetDelayAdapt();
            a->delays += gNdsNetDelay;
            if (sNetHave[who] < (a->tick + gNdsNetDelay + 1u)) sNetHave[who] = a->tick + gNdsNetDelay + 1u;
            pump(a, who, now);
            ndsNetLeadNote();
            send_packet(a, who, now);
        }
        else
        {
            pump(a, who, now);
            if (now >= a->resend) { send_packet(a, who, now); a->resend += 1.0; }
        }
        if (ready(a->tick) == 0u)
        {
            if (a->waiting == 0u) { a->waiting = 1u; a->resend = now + 1.0; if (a->tick > 100u) a->waits++; }
            a->look = now + 0.05;
            get(a);
            continue;
        }
        a->waiting = 0u;
        {
            const double done = now + work(a, who), due = a->shown + 1.0 + a->held;
            const double shown = fmax(retrace(a, done), due);

            if (a->tick > 100u) a->late += (u32)(shown - due + 0.5);
            a->gate = fmax(done, a->shown);     /* the queue holds one */
            a->shown = shown;
            a->held = (ndsNetBattleHold() != 0u) && (w.holds != 0u);
            if (w.twice != 0u) a->again = now + 0.35;
        }
        a->tick++;
        get(a);
    }
}

typedef struct { double late, waits, delay, last; u32 worst_waits, worst_holds; } Seen;

/* Thirty matches: a console's mean. */
static Seen see(Setup setup)
{
    Seen s = { 0.0, 0.0, 0.0, 0.0, 0u, 0u };
    u32 k, i;

    w = setup;
    srand(3);
    for (k = 0u; k < 30u; k++)
    {
        match(1u);
        for (i = 0u; i < w.consoles; i++)
        {
            const double of = 30.0 * w.consoles;

            s.late += c[i].late / of; s.waits += c[i].waits / of;
            s.delay += c[i].delays / GATES / of; s.last += c[i].delay / of;
            if (c[i].waits > s.worst_waits) s.worst_waits = c[i].waits;
            if (c[i].holds > s.worst_holds) s.worst_holds = c[i].holds;
        }
    }
    return s;
}

static u32 failed;
#define EXPECT(what) do { if (!(what)) { failed = 1u; \
    printf("%u consoles, line %d: %s (late %.1f, waits %.1f, worst %u, holds %u, delay %.2f, last %.2f)\n", \
           n, __LINE__, #what, s.late, s.waits, s.worst_waits, s.worst_holds, s.delay, s.last); } } while (0)

int main(void)
{
    u32 n, i;

    for (n = 2u; n <= NDS_NET_PORTS; n++)
    {
        const Setup now = { .consoles = n, .twice = 1u, .holds = 1u };
        Setup a;
        Seen s;
        double once;

        /* Nothing lost: the least delay does, and nobody waits. */
        s = see(now);
        EXPECT((s.late == 0.0) && (s.delay < NDS_NET_DELAY_LEAST + 0.01) && (s.waits < GATES / 100.0) && (s.worst_holds <= 4u));
        /* Without the holds whoever loaded first would wait at nearly every gate. */
        a = now; a.holds = 0u; s = see(a);
        EXPECT(s.worst_waits > (GATES * 8u) / 10u);
        /* One in thirty lost, or 5 ms at a time: a second packet spares nearly all of the late
         * pictures a single one leaves. */
        a = now; a.loss = 0.03; a.twice = 0u; s = see(a); once = s.late;
        a.twice = 1u; s = see(a);
        EXPECT((s.late < 1.0) && (s.late * 4.0 < once) && (s.delay < NDS_NET_DELAY_LEAST + 0.05));
        a.burst = 0.3; s = see(a);
        EXPECT((s.late < 1.0) && (s.delay < NDS_NET_DELAY_LEAST + 0.05));
        /* Dropouts of 25 ms, a tenth of the time: only a longer delay helps, and it comes. */
        a = now; a.loss = 0.1; a.burst = 1.5; a.fixed = NDS_NET_DELAY_LEAST; s = see(a); once = s.late;
        a.fixed = 0u; s = see(a);
        EXPECT((s.late * 2.0 < once) && (s.delay > NDS_NET_DELAY_LEAST + 0.3));
        /* It goes again when the link is good again. */
        a.loss_until = 600u; s = see(a);
        EXPECT((s.last < NDS_NET_DELAY_LEAST + 0.2) && (s.delay > NDS_NET_DELAY_LEAST));
        /* A console that stumbles once a second is followed. */
        a = now; a.stumble = 60u; s = see(a);
        EXPECT((s.delay < NDS_NET_DELAY_LEAST + 0.05) && (s.waits < GATES / 4.0));
    }
    /* The room's next match begins with what the last one has found. */
    w = (Setup){ .consoles = 2u, .twice = 1u, .holds = 1u, .loss = 0.3, .burst = 1.5 };
    srand(3); match(1u);
    { u32 was[2] = { c[0].delay, c[1].delay }; w.loss = 0.0; match(0u);
      for (i = 0u; i < 2u; i++) if ((was[i] <= NDS_NET_DELAY_LEAST) || (c[i].delays < 100.0 * was[i] + (GATES - 100.0))) { printf("the next match has forgotten the link: %u, %.0f\n", was[i], c[i].delays); failed = 1u; } }
    match(1u);
    for (i = 0u; i < 2u; i++) if (c[i].delay != NDS_NET_DELAY_LEAST) { printf("a new room begins with the old delay\n"); failed = 1u; }
    return (int)failed;
}
'''


def program(text):
    """The rules as they stand in the session, the model around them."""
    session, header = text, HEADER.read_text(encoding='utf-8')

    def define(source, pattern):
        lines = [re.sub(r'/\*.*$', '', line) for line in re.findall(rf'^#define {pattern}\b.*$', source, re.M)]
        assert lines, pattern
        return lines
    state = [re.sub(r'\s*/\*.*$', '', line) for line in
             re.findall(r'^(?:static u32 (?:sNetPeerTick\[NDS_NET_PORTS\]|sNetLead\w+|sNetHold)|volatile u32 gNdsNetHolds);.*$', session, re.M)]
    assert len(state) == 5, state
    delay = session[session.index('volatile u32 gNdsNetDelay = '):session.index('} sNetDelay;')] + '} sNetDelay;\n'
    return '\n'.join([STUB, *define(header, 'NDS_NET_PORTS'), *define(header, r'NDS_NET_DELAY_\w+'),
                      *define(session, r'NDS_NET_DELAY_\w+'), *define(session, r'NDS_NET_LEAD_\w+'),
                      'static u32 sNetHave[NDS_NET_PORTS];', *state, delay, *(function(session, n) for n in NAMES), MAIN])


class NetLockstepModelTests(unittest.TestCase):
    def test_late_pictures_and_waits(self):
        with tempfile.TemporaryDirectory() as folder:
            source, exe = Path(folder) / 'model.c', Path(folder) / 'model.exe'
            source.write_text(program(SESSION.read_text(encoding='utf-8')), encoding='utf-8')
            built = subprocess.run(['gcc', '-std=gnu11', '-O2', '-Wall', '-Wno-unused', '-DNDS_NET_LAB_LOBBY=0', str(source), '-o', str(exe), '-lm'],
                                   capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stderr[:3000])
            ran = subprocess.run([str(exe)], capture_output=True, text=True, timeout=300)
            self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr[:1000])

    def test_a_tick_sends_twice(self):
        text = SESSION.read_text(encoding='utf-8')
        done, gate = function(text, 'ndsNetBattleTickDone'), function(text, 'ndsNetBattleGate')
        # Behind the tick, and still as this tick: the others read from it how far this console is.
        self.assertLess(done.index('ndsNetSendInput();'), done.index('sNetTick++;'))
        self.assertLess(done.index('sNetLastDigestPair = pair;'), done.index('ndsNetSendInput();'))
        self.assertIn('ndsNetSendInput();', gate)

    def test_a_new_room_begins_anew(self):
        text = function(SESSION.read_text(encoding='utf-8'), 'ndsNetLockstepConfigure')
        self.assertRegex(text, r'if \(session != sNetSession\)\s+ndsNetDelayNewRoom\(\);\s+sNetSession = session;')


if __name__ == '__main__':
    unittest.main()
