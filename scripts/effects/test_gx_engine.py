"""A 3D engine that stops: nds_gx_engine.c and nds_gx_stream.c as they are, against an engine that takes no more commands,
in each of the ways that are known or feared. The one thing that must never happen is a word written by the processor into
the full queue of a stopped engine: that is where a console stands still."""
import re
import subprocess
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
UNIT = ROOT / 'src/nds/nds_gx_engine.c'
STREAM = ROOT / 'src/nds/nds_gx_stream.c'
PLATFORM = ROOT / 'src/nds/nds_platform.c'

MODEL = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef int IrqState;
#define NDS_COLD
#define TRUE 1
#define FALSE 0
/* Time, in ticks of 64 cycles: 263 lines a frame. */
#define LINE 34u
#define FRAME (263u * LINE)
#define ticksFromUsec(us) ((u32)((uint64_t)(us) * 523656u / 1000000u))
static u32 now, locked, retraces;

/* ---- the engine: 256 places, six commands' words a tick, a swap waits for the retrace */
enum { WORKS, DEAD, CLEAR_WAKES, POWER_WAKES, CLEAR_EMPTIES, DEAF, SHIFTED };
/* DEAF takes all, says it is idle, does nothing. SHIFTED wakes with its queue cleared, but still has a number of the matrix it
 * was reading, and what comes next begins with that; the power going off and on ends it. */
static u32 kind, stopped, stop_after = ~0u;     /* stops when so many more words are carried out */
static struct { u8 command, last; u32 word; } queue[256];
static u32 queued, level, stack_error, swap_waits, swaps, carried, powered = 12u, clears;
static u32 halted, commands, missing, ignored, most, args[40], nargs;
static int32_t scale[3] = { 4096, 4096, 4096 }, clip[16];
static const int32_t *read_clip(void) { for (int i = 0; i < 3; i++) clip[5 * i] = scale[i]; return clip; }
#define MATRIX_READ_CLIP read_clip()
static int parameters(u32 c)
{
    switch (c) { case 0x16: case 0x18: return 16; case 0x17: case 0x19: return 12; case 0x1b: return 3; case 0x23: return 2;
                 case 0: case 0x11: case 0x15: case 0x41: return 0; default: return 1; }
}
static void pass(u32 ticks);
static void place(u32 command, u32 word, u32 last)
{
    if (queued == 256u) {
        u32 waited = 0;
        while (queued == 256u && waited++ < 3 * FRAME) pass(1);
        if (queued == 256u) { halted++; printf("the processor stands: command %x\n", command); assert(0); }
    }
    queue[queued].command = (u8)command; queue[queued].word = word; queue[queued].last = (u8)last; queued++;
    most = queued > most ? queued : most;
}
static void takes(u32 word)
{
    if (!(powered & 8u)) { ignored++; return; }
    if (missing == 0u && word == 0u) { place(0, 0, 1); return; }      /* an empty word takes a place, too */
    if (missing == 0u) commands = word;
    else { missing--; place(commands & 255u, word, missing == 0u); if (missing) return; commands >>= 8; }
    while (commands != 0u && (missing = (u32)parameters(commands & 255u)) == 0u) { place(commands & 255u, 0, 1); commands >>= 8; }
}
static void carry_out(void)
{
    if (stopped && kind == DEAF) queued = 0;
    if (stopped || swap_waits || !queued || !(powered & 8u)) return;
    const u32 c = queue[0].command, w = queue[0].word, last = queue[0].last;
    memmove(queue, queue + 1, --queued * sizeof(queue[0])); carried++;
    if (stop_after != ~0u && stop_after-- == 0u) { stopped = 1; stop_after = ~0u; }
    if (parameters(c) > 1) {                    /* its numbers are counted, whosever they are */
        args[nargs++] = w;
        if (nargs < (u32)parameters(c)) return;
        nargs = 0;
    }
    else if (!last) return;
    if (c == 0x15) scale[0] = scale[1] = scale[2] = 4096;
    if (c == 0x1b) for (int i = 0; i < 3; i++) scale[i] = (int32_t)(((int64_t)scale[i] * (int32_t)args[i]) >> 12);
    if (c == 0x11) { level++; if (level > 31) stack_error = 1; }
    if (c == 0x12) level -= w;
    if (c == 0x50) swap_waits = 1;
}
static u32 status(void)
{
    pass(1);
    return (queued << 16) | (queued < 128u) << 25 | (queued == 0u) << 26 | (u32)((stopped && kind != DEAF) || swap_waits || queued) << 27 |
           (level & 31u) << 8 | stack_error << 15;
}
static void status_or(u32 bits)
{
    if (bits & (1u << 15)) stack_error = 0;
    if (!(bits & (1u << 29))) return;
    clears++;
    if (!stopped || kind == CLEAR_EMPTIES || kind == CLEAR_WAKES || kind == SHIFTED) queued = 0;
    if (kind == CLEAR_WAKES) stopped = nargs = 0;
    if (kind == SHIFTED && stopped) { stopped = 0; nargs = 1; }
}
static void power(u32 on, u32 bits)
{
    if (!on) powered &= ~bits;
    else { if ((kind == POWER_WAKES || kind == SHIFTED) && !(powered & 8u) && (bits & 8u)) stopped = queued = nargs = 0; powered |= bits; }
}

/* ---- DMA 0: 112 words whenever less than half the queue is taken */
#define DMA_BUSY (1u << 31)
#define DMA_FIFO (DMA_BUSY | 7u << 27)
#define DMA_IRQ_REQ (1u << 30)
#define IRQ_DMA0 1u
#define IRQ_VBLANK 2u
static u32 DMA_SRC_, DMA_DEST_, transfer, due_irq;
#define DMA_SRC(n) DMA_SRC_
#define DMA_DEST(n) DMA_DEST_
static void (*dma_ended)(void);
static u32 dma_cr(void) { pass(1); return transfer; }
static void dma_start(u32 control) { transfer = control; }
static void dma_run(void)
{
    static const char near_by[1];
    u32 n = transfer & 0x1fffffu;
    if (!(transfer & DMA_BUSY) || queued >= 128u || !(powered & 8u)) return;
    const u32 *from = (const u32 *)(((uintptr_t)near_by & ~(uintptr_t)0xffffffffu) | DMA_SRC_);
    u32 k = n < 112u ? n : 112u;
    n -= k; DMA_SRC_ += k * 4u;
    transfer = n ? (transfer & ~0x1fffffu) | n : transfer & ~(DMA_BUSY | 0x1fffffu);
    while (k--) takes(*from++);
    if (!n && (transfer & DMA_IRQ_REQ)) due_irq = 1;
}

/* ---- the interrupts and the clock */
typedef struct TickTask { void (*call)(struct TickTask *); u32 at; } TickTask;
static TickTask *tasks[8];
static void tickTaskStart(TickTask *t, void (*call)(TickTask *), u32 delay, u32 period)
{ (void)period; t->call = call; t->at = now + delay; for (int i = 0; i < 8; i++) if (!tasks[i] || tasks[i] == t) { tasks[i] = t; return; } assert(0); }
static void tickTaskStop(TickTask *t) { for (int i = 0; i < 8; i++) if (tasks[i] == t) tasks[i] = NULL; }
static u32 REG_VCOUNT_(void) { return (now / LINE + 192u) % 263u; }   /* a frame begins with its retrace */
static void pass(u32 ticks)
{
    while (ticks--) {
        now++;
        if (now % FRAME == 0u) { retraces++; if (swap_waits) { swap_waits = 0; swaps++; } }
        for (int i = 0; i < 6; i++) carry_out();
        dma_run();
        if (locked) continue;
        locked++;
        if (due_irq) { due_irq = 0; if (dma_ended) dma_ended(); }
        for (int i = 0; i < 8; i++) if (tasks[i] && (int32_t)(now - tasks[i]->at) >= 0) { TickTask *t = tasks[i]; tasks[i] = NULL; t->call(t); }
        locked--;
    }
}
static u32 tickGetCount(void) { pass(1); return now; }
static u32 cpuGetTiming(void) { return now * 64u; }
static u32 ndsPlatformVBlankCount(void) { return retraces; }
static IrqState irqLock(void) { return (int)locked++; }
static void irqUnlock(IrqState was) { locked = (u32)was; }
static void irqSet(u32 which, void (*call)(void)) { assert(which == IRQ_DMA0); dma_ended = call; }
static void irqEnable(u32 which) { (void)which; }
static void threadIrqWait(bool next, u32 which)
{ const u32 was = retraces, busy = transfer & DMA_BUSY; (void)next; (void)which; do pass(1); while (retraces == was && (transfer & DMA_BUSY) == busy); }
#define DC_FlushRange(at, bytes) ((void)(at), (void)(bytes))
#define armDrainWriteBuffer() ((void)0)
static void ndsPlatformQueueAwaitShown(void) { }
extern u32 gNdsStageGxQueuedWords;
u32 gNdsStageGxQueuedWords;
#define ndsStageGxKick() ((void)0)
static void ndsGxDma0WaitSlow(u32 site);
#define NDS_GX_DMA0_WAIT(site) do { if (dma_cr() & DMA_BUSY) ndsGxDma0WaitSlow(site); } while (0)

/* ---- the rest of the console */
#define REG_VCOUNT REG_VCOUNT_()
#define GL_TRANS_MANUALSORT 1u
#define GL_ALPHA_TEST 4u
#define GL_MAX_DEPTH 0x7fff
static u16 GFX_CONTROL, GFX_ALPHA_TEST, GFX_CLEAR_DEPTH;
static u32 GFX_CLEAR_COLOR, REG_DISPCNT;
static u32 glCurClearColor = 0x1f0c62u;
typedef struct { u16 asciiOffset; } ConsoleFont;
typedef struct { ConsoleFont font; u16 *fontBgMap; u16 fontCharOffset, fontCurPal; bool consoleInitialised; } PrintConsole;
static u16 map[24 * 32];
static PrintConsole console_live = { { 32 }, map, 768, 0, true }, *console_now = &console_live;
static PrintConsole *consoleSelect(PrintConsole *next) { PrintConsole *last = console_now; console_now = next; return last; }
static u32 notice;
#define NDS_LOWER_NOTICE_ENGINE 4u
static void ndsLowerScreenNotice(u32 who, u32 stands) { assert(who == 4u); notice = stands; }
#define FIFO ((volatile uint32_t *)0x04000400u)
static void put(volatile uint32_t *to, u32 word) { if (to == FIFO) { takes(word); if (now % 3 == 0) pass(1); else now += 0; } else *to = word; }
'''

GAME = r'''
static uint32_t *ndsGxsBurst(uint32_t *to, const uint32_t *from, uint32_t count) { while (count--) *to++ = *from++; return to; }
static void ndsGxDma0WaitSlow(u32 site)
{
    const u32 start = tickGetCount();
    while (dma_cr() & DMA_BUSY) if (tickGetCount() - start >= NDS_GX_ENGINE_PATIENCE) { ndsGxEngineStopped(site); return; }
}
static u32 buffer[8192], list[600], longest;
/* A list that lies in memory: corners, one packed word and its two numbers each. */
static void make_list(void) { for (u32 i = 0; i < 600; i += 3) { list[i] = NDS_GX_CMD_VTX16; list[i + 1] = i; list[i + 2] = 9; } }
static void draw(void)
{
    static const u32 matrix[16] = { 1 };
    ndsGxsWords(NDS_GX_CMD_MTX_LOAD4X4, matrix, 16);
    ndsGxs1(NDS_GX_CMD_MTX_PUSH, 0);
    for (u32 i = 0; i < 300; i++) { ndsGxs1(NDS_GX_CMD_COLOR, i); NDS_GX_VERTEX16(i, 5); }
    NDS_GX_DMA0_WAIT(6u);
    ndsGxsCall(list, 600);
    NDS_GX_DMA0_WAIT(1u);
    if (gNdsGxs.step == 0u) ndsGxsLook(128u);
    ndsGxs1(NDS_GX_CMD_MTX_POP, 1);
    ndsGxsCopy(list, 600);
}
static void retrace(void) { const u32 was = retraces; while (retraces == was) pass(1); }
/* A match's frame, and the present thread behind it: to its swap. */
static void recorded(void)
{
    const u32 start = now;
    ndsGxsRecordBegin(0); draw(); ndsGxsRecordSwap(); ndsGxsRecordEnd();
    retrace(); ndsGxsSend();
    for (;;) { retrace(); if (!ndsGxsUnswapped()) break; ndsGxsOverdue(); }
    if (now - start > longest) longest = now - start;
}
/* A menu's: into the engine itself. */
static void direct(void)
{
    const u32 start = now;
    ndsGxsDirect(); draw();
    if (ndsGxsLook(250u)) { takes(NDS_GX_CMD_SWAP); takes(1); takes(NDS_GX_CMD_SPE_EMI); takes(0); }
    retrace();
    if (now - start > longest) longest = now - start;
}
static const char *line(void)
{
    static char text[33];
    for (int i = 0; i < 32; i++) text[i] = map[15 * 32 + i] ? (char)(map[15 * 32 + i] - 768 + 32) : ' ';
    return text;
}
#define CHECK(c) if (!(c)) { printf("line %d: %s; line \"%s\", way %c, off %u, stops %u, queued %u, longest %u frames, swaps %u, most %u\n", __LINE__, #c, \
    line(), (char)gNdsGxStallWay, gNdsGxEngineOff, gNdsGxStallCount, queued, longest / FRAME, swaps, most); return 1; }
'''


def transformed(path):
    """The source as it is, but for the registers: what it writes there goes to the model."""
    text = re.sub(r'^#include [^\n]*\n', '', path.read_text(encoding='utf-8'), flags=re.M)
    text = re.sub(r'__attribute__\(\((?:used, )?section\("[^"]*"\)\)\)', '', text)
    text = re.sub(r'^( *)\*(p|NDS_GXS_FIFO|ndsGxsParam\(command\)) = ([^;]+);', r'\1put(\2, \3);', text, flags=re.M)
    text = re.sub(r'\bGFX_FIFO = ([^;]+);', r'takes(\1);', text)
    text = re.sub(r'\bGFX_STATUS \|= ([^;]+);', r'status_or(\1);', text)
    text = re.sub(r'\bGFX_STATUS\b', 'status()', text)
    text = re.sub(r'\bREG_POWERCNT &= ~([^;]+);', r'power(0u, \1);', text)
    text = re.sub(r'\bREG_POWERCNT \|= ([^;]+);', r'power(1u, \1);', text)
    text = re.sub(r'\bREG_POWERCNT\b', 'powered', text)
    text = re.sub(r'\bDMA_CR\(0\) = ([^;]+);', r'dma_start(\1);', text)
    text = re.sub(r'\bDMA_CR\(0\)', 'dma_cr()', text)
    return re.sub(r'/\* Eight words at a time.*?^\}\n', 'static uint32_t *ndsGxsBurst(uint32_t *, const uint32_t *, uint32_t);\n', text, flags=re.S | re.M)


def run(tmp_path, body):
    headers = ''.join(transformed(ROOT / 'include/nds' / n) for n in ('nds_gx_stream.h', 'nds_gx_engine.h'))
    c = tmp_path / 'engine.c'
    c.write_text('#define ARM9 1\n#define NDS_TICK_HUD 0\n' + MODEL + headers + transformed(UNIT) + transformed(STREAM) + GAME +
                 'int main(void)\n{\n    make_list(); ndsGxsSetBuffer(buffer, 8192);\n' + body + '    return 0;\n}\n', encoding='utf-8')
    exe = tmp_path / 'engine.exe'
    subprocess.run(['gcc', '-O1', '-std=gnu11', '-Wall', '-Wno-unused', str(c), '-o', str(exe)], check=True)
    done = subprocess.run([str(exe)], capture_output=True, text=True, timeout=120)
    assert done.returncode == 0, done.stdout + done.stderr


def test_one_that_works_is_left_alone(tmp_path):
    run(tmp_path, r'''
    for (int i = 0; i < 40; i++) recorded();
    CHECK(swaps == 40 && longest < 4 * FRAME && most < 256)
    for (int i = 0; i < 40; i++) direct();
    CHECK(swaps == 80 && !gNdsGxStallCount && !gNdsGxEngineOff && !gNdsGxEngineLine && !clears && !ignored && powered == 12)
''')


@pytest.mark.parametrize('frame', ['recorded', 'direct'])
@pytest.mark.parametrize('kind, way', [('DEAD', '-'), ('CLEAR_EMPTIES', '-'), ('CLEAR_WAKES', 'f'), ('POWER_WAKES', 'g'),
                                       ('SHIFTED', 'g')])
def test_one_that_stops_does_not_hold_the_game(tmp_path, frame, kind, way):
    """Wherever in a frame it stops: one long wait, then the game runs at its pace, with the engine or without it."""
    run(tmp_path, r'''
    for (u32 at = 0; at < 2200; at += 61) {
        kind = %(kind)s; stopped = 0; queued = missing = nargs = level = swap_waits = 0; powered = 12; gNdsGxEngineOff = 0; ndsGxsDirect();
        ndsGxEngineSceneBegins();
        %(frame)s(); stop_after = at; longest = 0;
        for (int i = 0; i < 4 && !gNdsGxStallCount; i++) %(frame)s();
        CHECK(gNdsGxStallCount == 1 && longest < 22 * FRAME && gNdsGxStallWay == '%(way)s')
        longest = 0; const u32 shown = swaps;
        for (int i = 0; i < 30; i++) %(frame)s();
        CHECK(longest < 4 * FRAME && gNdsGxStallCount == 1)
        CHECK('%(way)s' == '-' ? (gNdsGxEngineOff && !(powered & 8u) && (powered & 4u) && swaps == shown) :
                                 (!gNdsGxEngineOff && swaps >= shown + 30 && level == 0 && powered == 12))
        /* libnds writes to the ports whatever we think of it. */
        ndsGxsHold(); for (int i = 0; i < 400 && gNdsGxEngineOff; i++) takes(NDS_GX_CMD_TEXIMAGE); ndsGxsRelease();
        if (gNdsGxEngineOff) CHECK(ignored >= 400)
        gNdsGxStallCount = 0; sNdsGxSince -= NDS_GX_TRIES_TICKS;
    }
''' % {'kind': kind, 'way': way, 'frame': frame})


def test_a_command_that_was_cut_off_gets_its_words(tmp_path):
    run(tmp_path, r'''
    recorded();
    /* Seven of a matrix's sixteen numbers: nobody sends the rest. */
    ndsGxsDirect(); takes(NDS_GX_CMD_MTX_LOAD4X4); for (int i = 0; i < 7; i++) takes(i);
    CHECK(missing == 9)
    ndsGxEngineStopped(6u);
    CHECK(gNdsGxStallWay == 'z' && missing == 0 && !gNdsGxEngineOff && !clears)
    recorded(); CHECK(swaps == 2 && gNdsGxStallCount == 1)
''')


def test_an_engine_has_to_do_something_before_it_counts_as_awake(tmp_path):
    run(tmp_path, r'''
    recorded(); kind = DEAF; stopped = 1;
    ndsGxEngineStopped(1u);
    CHECK(gNdsGxStallWay == '-' && gNdsGxEngineOff)
''')


def test_the_next_scene_tries_again_and_the_player_is_told(tmp_path):
    run(tmp_path, r'''
    recorded(); kind = DEAD; stop_after = 900; recorded();
    char first[33]; strcpy(first, line());
    CHECK(!strncmp(first, "3D CHIP STOPPED C01 ", 20) && !strcmp(first + 28, " -  "))        /* the 32nd column is beyond the edge */
    char status_then[9]; sprintf(status_then, "%08X", gNdsGxStallGxstat);
    CHECK(!strncmp(first + 20, status_then, 8) && NDS_GX_QUEUED(gNdsGxStallGxstat) >= 128)
    for (int i = 0; i < 2000; i++) retrace();                      /* half a minute: it still stands */
    memset(map, 0, sizeof(map)); ndsGxEnginePictureShown();
    CHECK(!strcmp(line(), first) && notice)
    /* A build without the lower screen's picture: the console's own letters, from tile 0 on, in its own palette. */
    console_live.fontCharOffset = 0; console_live.fontCurPal = 15; ndsGxEnginePictureShown();
    CHECK(map[15 * 32] == (0xf000 | ('3' - 32)) && map[15 * 32 + 2] == 0xf000)
    console_live.fontCharOffset = 768; console_live.fontCurPal = 0;
    /* The next scene: still dead, off again. The one after it: the engine's power brings it back. */
    ndsGxEngineSceneBegins(); CHECK(gNdsGxEngineOff && powered == 4)
    kind = POWER_WAKES; GFX_CLEAR_COLOR = 0; ndsGxEngineSceneBegins();
    CHECK(!gNdsGxEngineOff && powered == 12 && gNdsGxStallWay == 'p' && GFX_CLEAR_COLOR == 0x1f0c62u && GFX_CLEAR_DEPTH == 0x7fff && level == 0)
    const u32 shown = swaps; recorded(); direct(); CHECK(swaps == shown + 2 && ndsGxsIsDirect())
    ndsGxEnginePictureShown(); CHECK(line()[29] == 'p' && notice)
    for (int i = 0; i < 1300; i++) retrace();                      /* and goes, but not what somebody has written there since */
    map[15 * 32 + 3] = 999; ndsGxEnginePictureShown();
    CHECK(!notice && !gNdsGxEngineLine && map[15 * 32] == 768 && map[15 * 32 + 3] == 999)
''')


def test_a_dead_engine_lasts_any_number_of_scenes(tmp_path):
    """Its queue is never cleared: no try may put a word into it once it is full."""
    run(tmp_path, r'''
    recorded(); kind = DEAD; stop_after = 900; recorded(); CHECK(gNdsGxEngineOff)
    for (int i = 0; i < 40; i++) { ndsGxEngineSceneBegins(); direct(); recorded(); }
    CHECK(gNdsGxEngineOff && !halted && most <= 256 && gNdsGxStallCount == 1)
''')


def test_pictures_without_anything_drawn_add_up(tmp_path):
    """The credits begin with a hundred and forty of them: a viewport and its return, no swap."""
    run(tmp_path, r'''
    direct(); kind = DEAD; stopped = 1;
    for (int i = 0; i < 140; i++) { ndsGxsDirect(); ndsGxsViewport(1); ndsGxsViewport(2); retrace(); }
    CHECK(gNdsGxEngineOff && gNdsGxStallCount == 1 && gNdsGxStallSite == NDS_GX_SITE_LOOK)
''')


def test_one_that_stops_again_and_again_is_given_up_until_the_next_scene(tmp_path):
    run(tmp_path, r'''
    kind = CLEAR_WAKES; recorded();
    for (int i = 0; i < 4; i++) { stop_after = 700; recorded(); recorded(); }
    CHECK(gNdsGxStallCount == 4 && gNdsGxEngineOff && gNdsGxStallWay == '-')
    ndsGxEngineSceneBegins(); CHECK(!gNdsGxEngineOff && gNdsGxStallWay == 'p')
    /* Once in a while costs a hiccup each time, no more. */
    for (int i = 0; i < 8; i++) { for (int k = 0; k < 700; k++) retrace(); stop_after = 700; recorded(); recorded(); }
    CHECK(gNdsGxStallCount == 12 && !gNdsGxEngineOff && gNdsGxStallWay == 'f')
''')


def test_a_swap_that_finds_no_room_goes_out_later(tmp_path):
    run(tmp_path, r'''
    ndsGxsRecordBegin(0); draw(); ndsGxsRecordSwap(); ndsGxsRecordEnd(); retrace(); ndsGxsSend();
    while (ndsGxsSending()) pass(1);
    stopped = 1; while (queued < 253) place(NDS_GX_CMD_COLOR, 0, 1);          /* it is behind, but it works */
    retrace(); ndsGxsOverdue(); retrace(); ndsGxsOverdue(); pass(80 * LINE);
    CHECK(ndsGxsUnswapped() && queued == 253 && !swaps)
    stopped = 0; retrace(); ndsGxsOverdue(); retrace(); ndsGxsOverdue(); retrace(); retrace();
    CHECK(!ndsGxsUnswapped() && swaps == 1 && !gNdsGxStallCount)
''')


QUEUE = r'''
#include <stdint.h>
#include <stdio.h>
typedef uint32_t u32; typedef int32_t s32;
#define TRUE 1u
#define FALSE 0u
#define NDS_GX_SITE_SWAP 13u
typedef struct { u32 target, sent; } NDSQueuedFrame;
static NDSQueuedFrame sNdsQueue[2];
static u32 sNdsQueueShown, sNdsQueueCount, sNdsQueueShownAt[4], sNdsQueueSentAt, gNdsQueueCounts[4], sVBlankCount = 1000, gNdsGxEngineOff;
static u32 unswapped, busy, stops, overdue, sends;
static u32 ndsGxsUnswapped(void) { return unswapped; }
static void ndsGxsOverdue(void) { overdue++; }
static u32 ndsPlatformEngineIdle(void) { return !busy; }
static void ndsPlatformQueueCommit(const NDSQueuedFrame *frame) { (void)frame; }
static void ndsGxsSend(void) { sends++; }
static void ndsGxEngineStopped(u32 site) { if (site == 13u) stops++; gNdsGxEngineOff = 1; }
@CODE@
static void seal(u32 target) { sNdsQueue[sNdsQueueCount & 1u] = (NDSQueuedFrame){ target, 0 }; sNdsQueueCount++; ndsPlatformQueueAdvance(FALSE); }
static void retrace(void) { sVBlankCount++; ndsPlatformQueueAdvance(TRUE); }
#define CHECK(c) if (!(c)) { printf("line %d: %s; shown %u of %u, stops %u, sends %u\\n", __LINE__, #c, sNdsQueueShown, sNdsQueueCount, stops, sends); return 1; }
int main(void)
{
    seal(sVBlankCount + 1); CHECK(sends == 1) retrace(); CHECK(sNdsQueueShown == 1 && !stops)
    /* A frame that is long overdue when it is sent, a slow card's: its engine has as much time as any other's. */
    seal(sVBlankCount - 40); CHECK(sends == 2)
    busy = 1; for (int i = 0; i < 8; i++) retrace();
    CHECK(sNdsQueueShown == 1 && !stops)
    busy = 0; retrace(); CHECK(sNdsQueueShown == 2 && !stops)
    /* One whose end never comes is given up after ten retraces, once, and shown without its 3D; */
    seal(sVBlankCount + 1); busy = 1; for (int i = 0; i < 9; i++) retrace();
    CHECK(sNdsQueueShown == 2 && !stops) retrace(); CHECK(sNdsQueueShown == 3 && stops == 1)
    /* and from then on a frame a retrace. */
    for (int i = 0; i < 20; i++) { seal(sVBlankCount + 1); retrace(); CHECK(sNdsQueueShown == sNdsQueueCount) }
    CHECK(stops == 1 && !overdue && sends == 23)
    return 0;
}
'''


def test_the_frame_queue_passes_by_an_engine_that_is_off(tmp_path):
    text = PLATFORM.read_text(encoding='utf-8')
    at = text.index('static void ndsPlatformQueueAdvance(u32 retrace)\n{')
    c = tmp_path / 'queue.c'
    c.write_text(QUEUE.replace('@CODE@', text[at:text.index('\n}\n', at) + 3]), encoding='utf-8')
    exe = tmp_path / 'queue.exe'
    subprocess.run(['gcc', '-O1', '-std=gnu11', '-Wall', str(c), '-o', str(exe)], check=True)
    done = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
    assert done.returncode == 0, done.stdout + done.stderr
