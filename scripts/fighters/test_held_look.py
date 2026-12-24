"""A new look waits for a frame that has room of its own, three draws at the most and never where the old one has a joint
too many, and shows other pictures on whichever list of the slot is its own but for them.

Compiled from the sources: the frame's room (ndsHostBattleOwnTicks, taskman_seam_battle_host.c) against the sum it stands
for, over the clock's end as well; the rule (ndsFtrHoldLook, renderer_fighter_steady.c) over fighters who change their look
at random in frames of random room; and the search of the list (ndsFtrLeanLooksEntry, ndsFtrLeanPacketSet,
nds_renderer_native_lean_*.c) over random slots against its definition."""
import re
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
HOST = (ROOT / 'src/port/taskman_seam_battle_host.c').read_text(encoding='utf-8')
STEADY = (ROOT / 'src/port/renderer_fighter_steady.c').read_text(encoding='utf-8')
BLOCKS = (ROOT / 'src/nds/nds_renderer_native_lean_blocks.c').read_text(encoding='utf-8')
ENTRIES = (ROOT / 'src/nds/nds_renderer_native_lean_entries.c').read_text(encoding='utf-8')
LEAN_H = (ROOT / 'include/nds/renderer_fighter_lean.h').read_text(encoding='utf-8')

HEAD = r'''
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint8_t u8; typedef uint32_t u32; typedef int32_t s32; typedef uint64_t u64;
#define TRUE 1
#define FALSE 0
#define NDS_FIGHTER_PACKET_COLD_CODE
#define GMCOMMON_PLAYERS_MAX 4
static u32 rnd_state = 20261223u;
static u32 rnd(u32 n) { rnd_state = rnd_state * 1664525u + 1013904223u; return (u32)(((u64)rnd_state * n) >> 32); }

/* the frame */
static u32 clock_now, sNdsBattleDrawStart, gNdsBattleIterationStartTick, gNdsBattleFrameTicks;
static struct { u32 draw; } sNdsBattlePace;
static u32 cpuGetTiming(void) { return clock_now; }

/* the fighter: what his joints show now, and the memo of the list on the screen */
#define ARRAY_COUNT(a) (sizeof(a) / sizeof((a)[0]))
#define DOBJ_FLAG_NOTEXTURE (1 << 0)
#define DOBJ_FLAG_HIDDEN (1 << 1)
typedef struct { const void *dl; int flags; } DObj;
typedef struct { u32 set, nds_p4_content; DObj *joints[37]; } FTStruct;
typedef struct { struct { const DObj *dobj; } events[74]; u32 event_count; } NDSFtrDrawMemoSlot;
static NDSFtrDrawMemoSlot sNdsFtrDrawMemo[4];
static u32 has, own_ticks, spare_ticks;
static u32 ndsFtrSetOf(const FTStruct *fp) { return fp->set; }
static u32 own(void) { return own_ticks; }
static u32 ndsHostBattleSpareTicks(void) { return spare_ticks; }

/* the slot's lists */
#define NDS_FTR_LEAN_KEY_WORDS 6u
#define NDS_FTR_LEAN_ENTRIES 2u
#define NDS_FTR_LEAN_SPARE 2u
#define NDS_FTR_LEAN_VALID_WIDE 2u
#define NDS_FTR_LEAN_ENTRY_NONE 0xffffffffu
typedef struct { u32 key[6]; } NDSFtrLeanVariant;
typedef struct { u32 resident; } NDSFighterPacket;
typedef struct { u32 valid, key[6], variant_max, variant_count, tint_folds, tint_set_generation, fence_needed, fence, all_pinned, set; } NDSFtrLeanEntryState;
typedef struct { NDSFtrLeanEntryState entry[3]; u32 active; u32 *spare_buf; u32 spare_gen; } NDSFtrLeanSlotState;
static NDSFtrLeanSlotState sNdsFtrLeanSlots[4];
static NDSFtrLeanVariant base_record[3];
static NDSFighterPacket packets[3];
static u32 exact[3];            /* the entry has a record of the very key */
static u32 gNdsFighterTintSetGeneration = 7u, sNdsRendererHardwareTextureKeyGeneration = 5u, sNdsRendererRuntimeTextureCacheEvictCount = 3u, gNdsTaskmanHeapGeneration = 9u;
static NDSFtrLeanVariant *ndsFtrLeanVariantRecord(u32 slot, u32 e, u32 r) { (void)slot; (void)r; return &base_record[e]; }
static NDSFighterPacket *ndsFtrLeanEntryPacket(u32 slot, u32 e) { (void)slot; return &packets[e]; }
static s32 ndsFighterPacketTexturesResident(const NDSFighterPacket *p) { return (s32)p->resident; }
'''

MAIN = r'''
static u32 ndsFtrLeanEntryMatch(u32 slot, u32 e, const u32 *key, u32 fence)
{ (void)slot; (void)key; return (fence == (5u ^ (3u << 16)) && exact[e]) ? e : NDS_FTR_LEAN_ENTRY_NONE; }

static u32 frames(void)
{
    u32 bad = 0u, i;

    for (i = 0u; i < 200000u; i++) {
        const u32 start = rnd(3u) ? rnd(1u << 30) : 0u - rnd(900000u), tick = rnd(700000u), in_draw = rnd(2u), spent = in_draw ? rnd(500000u) : 0u;
        u64 used; u32 room;

        gNdsBattleFrameTicks = 1u + rnd(2u); gNdsBattleIterationStartTick = start | 1u; sNdsBattlePace.draw = rnd(500000u);
        clock_now = gNdsBattleIterationStartTick + tick + spent;
        sNdsBattleDrawStart = in_draw ? gNdsBattleIterationStartTick + tick : 0u;
        if (in_draw && sNdsBattleDrawStart == 0u) continue;
        used = (u64)tick + spent + (sNdsBattlePace.draw > spent ? sNdsBattlePace.draw - spent : 0u) + NDS_BATTLE_AFTER_DRAW;
        room = used < 560190ull * gNdsBattleFrameTicks ? (u32)(560190ull * gNdsBattleFrameTicks - used) : 0u;
        bad += ndsHostBattleOwnTicks() != room;
    }
    gNdsBattleIterationStartTick = 0u;
    return bad + (ndsHostBattleOwnTicks() != 0u);
}

/* `fp` in random joints that show something, over a list that has nearly the same ones, some of them with a pair: TRUE when
 * one of the list's shows nothing now, or three others do. */
static u32 dress(u32 slot, FTStruct *fp)
{
    static const u32 something[2] = { 0xdf000000u, 0x5aa0u }, nothing[2] = { 0xdf000000u, 0u };
    static DObj joint[4][37];
    NDSFtrDrawMemoSlot *memo = &sNdsFtrDrawMemo[slot];
    const u32 part = rnd(10u), moves = rnd(4u) ? 40u : 1u + rnd(3u);
    u32 i, gone = 0u, come = 0u;

    fp->nds_p4_content = rnd(2u) * 9u; memo->event_count = 0u;
    for (i = 0u; i < 37u; i++) {
        DObj *j = &joint[slot][i]; const u32 was = rnd(10u) < part, shows = rnd(moves) ? was : !was;

        fp->joints[i] = j; j->flags = 0x10000; j->dl = (!shows || (!fp->nds_p4_content && rnd(3u) == 0u)) ? nothing : something;
        if (!shows) switch (rnd(4u)) {      /* (An empty list is nothing in a content only.) */
            case 0u: fp->joints[i] = NULL; break;
            case 1u: j->dl = NULL; break;
            case 2u: j->flags |= DOBJ_FLAG_HIDDEN; break;
            default: if (!fp->nds_p4_content) j->flags |= DOBJ_FLAG_NOTEXTURE; break;
        }
        if (was) memo->events[memo->event_count++].dobj = j;
        if (was && rnd(8u) == 0u) memo->events[memo->event_count++].dobj = j;
        gone += was && !shows; come += shows && !was;
    }
    return gone != 0u || come > 2u;
}

/* Four fighters, 60,000 frames: what each of their looks waited. */
static u32 looks(u32 *shown, u32 *longest, u32 *forms)
{
    static const u32 ticks[3] = { NDS_FTR_HOLD_ROOM_HELD, NDS_FTR_HOLD_ROOM_PICTURES, NDS_FTR_HOLD_ROOM_NEW };
    u32 bad = 0u, frame, slot;

    for (frame = 0u; frame < 60000u; frame++)
        for (slot = 0u; slot < 4u; slot++) {
            FTStruct fp; const u32 kind = rnd(3u), room = (own_ticks = rnd(330000u)) < (spare_ticks = rnd(3u) ? 900000u : rnd(330000u)) ? own_ticks : spare_ticks;
            u32 wait, form;

            if (rnd(3u) == 0u) { sNdsFtrHeld[slot] = 0u; continue; }     /* nothing new */
            form = dress(slot, &fp);
            fp.set = 5u; has = kind == 0u ? nNDSFtrLeanSetHeld : kind == 1u ? nNDSFtrLeanSetShown : nNDSFtrLeanSetNone;
            wait = ndsFtrHoldLook(slot, &fp);
            bad += wait != (sNdsFtrHeld[slot] < 3u && room < ticks[kind] && !form); *forms += form && room < ticks[kind];
            if (wait) { if (++sNdsFtrHeld[slot] > *longest) *longest = sNdsFtrHeld[slot]; } else { sNdsFtrHeld[slot] = 0u; ++*shown; }
        }
    return bad;
}

static u32 lists(u32 *found)
{
    u32 bad = 0u, round, e, i;

    for (round = 0u; round < 300000u; round++) {
        NDSFtrLeanSlotState *s = &sNdsFtrLeanSlots[2]; u32 key[6], heap = 0u, want = NDS_FTR_LEAN_ENTRY_NONE, set, wide, fit[3];

        memset(s, 0, sizeof(*s));
        for (i = 0u; i < 6u; i++) key[i] = rnd(1000u);
        s->active = rnd(2u); s->spare_buf = rnd(4u) ? &heap : NULL; s->spare_gen = rnd(5u) ? 9u : 8u;
        wide = rnd(6u) == 0u;
        for (e = 0u; e < 3u; e++) {
            NDSFtrLeanEntryState *es = &s->entry[e]; u32 *base = base_record[e].key;

            es->valid = rnd(5u) != 0u; es->variant_max = rnd(6u) ? 2u + rnd(6u) : rnd(2u); es->variant_count = rnd(3u);
            es->tint_folds = rnd(4u) == 0u; es->tint_set_generation = rnd(3u) ? 7u : 6u; es->fence_needed = rnd(4u) == 0u;
            es->fence = rnd(3u) ? (5u ^ (3u << 16)) : 1u; es->all_pinned = rnd(3u) != 0u; es->set = rnd(3u); packets[e].resident = rnd(4u) != 0u;
            memcpy(es->key, key, sizeof(key)); memcpy(base, key, sizeof(key)); es->key[0] ^= 1u; base[0] ^= 1u;
            if (es->variant_count) es->key[1 + rnd(5u)] ^= rnd(2u);     /* (The base says what the list is of.) */
            if (rnd(2u)) { const u32 w = 1u + rnd(5u); base[w] ^= 1u; if (!es->variant_count) es->key[w] ^= 1u; }
            exact[e] = rnd(5u) == 0u;
            fit[e] = es->valid && es->variant_max >= 2u && !(es->tint_folds && es->tint_set_generation != 7u) &&
                !(es->fence_needed && es->fence != (5u ^ (3u << 16))) && (es->all_pinned || packets[e].resident) &&
                memcmp((es->variant_count ? base : es->key) + 1, key + 1, 5u * sizeof(u32)) == 0;
        }
        if (wide && s->entry[s->active].valid) s->entry[s->active].valid = 1u | NDS_FTR_LEAN_VALID_WIDE; else wide = 0u;
        /* The one on the screen, the other, the spare: that only while its buffer stands, it can come in, and it is not the state itself. */
        if (fit[s->active]) want = s->active;
        else if (fit[s->active ^ 1u]) want = s->active ^ 1u;
        else if (fit[2] && s->spare_buf && s->spare_gen == 9u && !wide && !exact[2]) want = 2u;
        i = ndsFtrLeanLooksEntry(2u, key);
        bad += i != want; *found += want != NDS_FTR_LEAN_ENTRY_NONE;

        set = rnd(3u);
        for (e = 0u, i = 0u; e < 3u; e++)
            i |= (s->entry[e].valid && s->entry[e].set == set && (e < 2u || (s->spare_buf && s->spare_gen == 9u))) << (e == s->active);
        bad += lists_set(2u, set) != ((i & 1u) ? nNDSFtrLeanSetHeld : (i & 2u) ? nNDSFtrLeanSetShown : nNDSFtrLeanSetNone);
    }
    return bad;
}

int main(void)
{
    u32 shown = 0u, longest = 0u, forms = 0u, found = 0u;
    const u32 a = frames(), b = looks(&shown, &longest, &forms), c = lists(&found);

    printf("%u %u %u %u %u %u %u", a, b, c, shown, longest, forms, found);
    return 0;
}
'''


def between(text, start, end):
    i = text.index(start)
    return text[i:text.index(end, i)]


def function(text, name):
    """The definition of `name`, whose type may stand on the line before."""
    return re.search(rf'^[^\n{{}};#/ ][^\n;]*(?:\n)?\b{name}\([^;{{]*\)\n\{{.*?^\}}', text, re.M | re.S)[0]


def test_looks_wait_for_a_frame_with_room(tmp_path):
    vblank = re.search(r'#define NDS_BATTLE_VBLANK_TICKS (\d+)u', HOST)
    assert vblank and vblank[1] == '560190'
    kinds = re.search(r'enum\n\{\n    nNDSFtrLeanSetNone.*?\};', LEAN_H, re.S)[0]
    steady = between(STEADY, '#define NDS_FTR_HOLD_ROOM_HELD', '#if NDS_TICK_HUD\nvolatile u32 gNdsFtrHoldMode')
    code = '\n'.join((
        HEAD, kinds, vblank[0], between(HOST, '#define NDS_BATTLE_AFTER_DRAW', 'u32 ndsHostBattleOwnTicks'),
        function(HOST, 'ndsHostBattleOwnTicks'),
        steady, '#define NDS_FTR_HOLD_COUNT(index) ((void)0)', '#define NDS_TICK_HUD 0',
        'static u32 seen(u32 slot, u32 set) { (void)slot; (void)set; return has; }',
        # (The rule asks the stand-ins; the real room and the real lists are tried beside it.)
        function(STEADY, 'ndsFtrLookTicks').replace('ndsFtrLeanPacketSet(', 'seen('),
        function(STEADY, 'ndsFtrFormMoved'),
        function(STEADY, 'ndsFtrHoldLook').replace('ndsHostBattleOwnTicks(', 'own('),
        'static u32 ndsFtrLeanEntryMatch(u32 slot, u32 e, const u32 *key, u32 fence);',
        function(BLOCKS, 'ndsFtrLeanLooksEntry'),
        function(ENTRIES, 'ndsFtrLeanPacketSet').replace('ndsFtrLeanPacketSet(', 'lists_set('),
        MAIN))
    source, program = tmp_path / 'held.c', tmp_path / 'held.exe'
    source.write_text(code, encoding='utf-8')
    subprocess.run(['gcc', '-std=gnu11', '-O2', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function', '-o', str(program), str(source)], check=True)
    room, rule, search, shown, longest, forms, found = map(int, subprocess.run([str(program)], check=True, capture_output=True, text=True).stdout.split())
    assert (room, rule, search) == (0, 0, 0)
    assert longest == 3 and shown > 50000 and forms > 10000 and found > 50000


def test_a_dearer_look_asks_for_more():
    held, pictures, new = (int(re.search(rf'#define NDS_FTR_HOLD_ROOM_{n} (\d+)u', STEADY)[1]) for n in ('HELD', 'PICTURES', 'NEW'))
    assert held < pictures < new < 560190
