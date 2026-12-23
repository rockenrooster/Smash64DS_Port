/* A load's files, read ahead of it.
 *
 * A scene that loads asks for a file, stands still until the card has given it,
 * works on it, and asks for the next. On a slow card a match of four stood
 * still for 99 of the 164 VBlanks that its load took (2026-12-23). What it will
 * ask for is known: loads.bin says it, a list for every match, one for each
 * stage and one for each fighter (scripts/nds_load_lists.py makes it of
 * scripts/loads/load_lists.txt). The ARM7 reads by those lists while this CPU
 * works, and most of what the scene then asks for lies here already.
 *
 * - THE BUFFER is the top of the general heap, lent and not allocated: whoever
 *   allocates that far has it back at once (ndsLoadAheadYield), also while the
 *   ARM7 is writing into it: it is told to stop first, and says when it has.
 * - WHOSE TURN IT IS. The ARM7 goes on with this list only while nobody else
 *   wants the card, and looks after every 8 KB (nds_audio_main.c): the scene's
 *   own read is the next, then a sound's; the music's thread is above them all.
 * - A LIST CAN ONLY COST TIME. Nothing says that a file is read by it: a read
 *   that finds its bytes here takes them, any other goes to the card as ever.
 *   What lies here is what the card gave for that place of the ROM.
 * - THE CACHE. A piece's lines are written back and dropped before it is asked
 *   for (ndsAudioStorageReadQueue) and not again when it has come. That is
 *   enough as long as none of them can get into the cache in between: nobody
 *   reads this memory but ndsLoadAheadTake, and only a piece that is here, and
 *   memcpy reads no byte behind its source (nds_fast_mem.c; there is no preload
 *   instruction in the program, 2026-12-23).
 * - A CARD THAT REFUSES something, or gives a file that is not what was built,
 *   is not read ahead any more in that load: a refused piece is forgotten and
 *   the scene asks for it itself, and a file's second reading comes from the
 *   card (ndsAudioStorageForget). */

#include <calico.h>
#include <string.h>

#include <nds/nds_audio_storage.h>
#include <nds/nds_card_errors.h>
#include <nds/nds_cold.h>
#include <nds/nds_load_ahead.h>
#include <nds/arm9/cache.h>

#define NDS_LOAD_AHEAD_SECTOR 512u
/* A piece is a read of the list's, in one go of the ARM7's. */
#define NDS_LOAD_AHEAD_PIECE 8192u
#define NDS_LOAD_AHEAD_PIECES 64u
#define NDS_LOAD_AHEAD_LINES NDS_AUDIO_STORAGE_AHEAD_MAX
#define NDS_LOAD_AHEAD_ROWS 768u
/* The memory: this much if as much again stays free below it, or less, down to
 * the least that is worth it. An allocation that reaches it takes some more
 * than it needs, so that the next small ones do not each come here. */
#define NDS_LOAD_AHEAD_BYTES (128u * 1024u)
#define NDS_LOAD_AHEAD_STEP (16u * 1024u)
#define NDS_LOAD_AHEAD_LEAST (48u * 1024u)
#define NDS_LOAD_AHEAD_KEEP (64u * 1024u)
#define NDS_LOAD_AHEAD_SLACK 4096u
#define NDS_LOAD_AHEAD_LAST (16u * 1024u)
/* A piece nobody has asked for when so many later ones have been: a line that
 * is stale. Its place is free. */
#define NDS_LOAD_AHEAD_PASSED 12

/* loads.bin: this head, the lists' keys with where each begins (in words), and
 * the lists: how many rows, then the rows. */
#define NDS_LOAD_AHEAD_MAGIC 0x3153444cu /* "LDS1" */
typedef struct NdsLoadAheadHead
{
    uint32_t magic;
    uint32_t sector;    /* the file's own place in the ROM it was made for */
    uint32_t files;     /* in that ROM */
    uint32_t turns;     /* the phases in which the fighters' rows take turns */
    uint32_t lists;
} NdsLoadAheadHead;
/* A row: which sectors, and in which phase of the load. */
#define NDS_LOAD_AHEAD_ROW_SECTOR(row_) ((row_) & 0x7ffffu)
#define NDS_LOAD_AHEAD_ROW_COUNT(row_) (((row_) >> 19) & 0xffu)
#define NDS_LOAD_AHEAD_ROW_PHASE(row_) ((row_) >> 27)
#define NDS_LOAD_AHEAD_PHASES 32u

enum { NDS_LOAD_AHEAD_FREE, NDS_LOAD_AHEAD_COMING, NDS_LOAD_AHEAD_HERE };

typedef struct NdsLoadAheadPiece
{
    uint32_t offset;    /* in the ROM */
    uint32_t bytes;
    uint8_t *at;
    uint32_t taken;     /* as far as anybody has read it */
    uint16_t order;
    uint8_t state;
    uint8_t line;
} NdsLoadAheadPiece;

/* At the top of the lent memory. The lines are the ARM7's to write. */
typedef struct NdsLoadAhead
{
    NdsAudioStorageRequest lines[NDS_LOAD_AHEAD_LINES];
    NdsLoadAheadPiece pieces[NDS_LOAD_AHEAD_PIECES];
    uint32_t rows[NDS_LOAD_AHEAD_ROWS];
    uint32_t row_count;
    uint32_t row;       /* the next one, */
    uint32_t row_done;  /* and how much of it is under way */
    uint32_t busy;      /* the lines that are */
    uint32_t refused;   /* the card has refused one: this was the last */
    uint8_t *base;
    uint8_t *top;
    uint8_t *head;      /* where the next piece goes */
    uint16_t order;
    uint16_t last;      /* the latest piece anybody has read */
} NdsLoadAhead;

static NdsLoadAhead *sLoadAhead;

/* Of the last load: what was read ahead and what of it was taken, how often the
 * scene had to wait for a piece, what it asked the card for itself. */
__attribute__((used)) volatile uint32_t gNdsLoadAheadBytes;
__attribute__((used)) volatile uint32_t gNdsLoadAheadTaken;
__attribute__((used)) volatile uint32_t gNdsLoadAheadWaits;
__attribute__((used)) volatile uint32_t gNdsLoadAheadMissed;
__attribute__((used)) volatile uint32_t gNdsLoadAheadStops;

#if defined(NDS_LAB_FOURCPU_WORDS) && NDS_LAB_FOURCPU_WORDS
/* LAB: the heap grows into the buffer on purpose, at every so many-th read of
 * the scene's (0: never), and what the allocation got must stay its own
 * (ndsLabLoadAheadSqueezeNow). NoStop leaves out what sees to that. */
__attribute__((used)) volatile uint32_t gNdsLabLoadAheadSqueeze;
__attribute__((used)) volatile uint32_t gNdsLabLoadAheadNoStop;
/* How often; how often the ARM7 was at a piece that lay there; how many words
 * somebody else wrote. */
__attribute__((used)) volatile uint32_t gNdsLabLoadAheadSqueezes;
__attribute__((used)) volatile uint32_t gNdsLabLoadAheadCaught;
__attribute__((used)) volatile uint32_t gNdsLabLoadAheadSpoiled;
/* What an allocation waited for a stop, in all and at the most (tickGetCount). */
__attribute__((used)) volatile uint32_t gNdsLabLoadAheadStopTicks;
__attribute__((used)) volatile uint32_t gNdsLabLoadAheadStopTicksMax;
#endif

/* Which pieces have come. A refused one, or one the ARM7 was told to leave, is
 * as if it had never been asked for. */
static void ndsLoadAheadCollect(NdsLoadAhead *a)
{
    uint32_t i;

    for (i = 0u; (i < NDS_LOAD_AHEAD_PIECES) && (a->busy != 0u); i++)
    {
        NdsLoadAheadPiece *p = &a->pieces[i];
        int came;

        if (p->state != NDS_LOAD_AHEAD_COMING) continue;
        came = ndsAudioStorageAheadPoll(&a->lines[p->line]);
        if (came == 0) continue;
        a->busy &= ~(1u << p->line);
        p->state = (came == 1) ? NDS_LOAD_AHEAD_HERE : NDS_LOAD_AHEAD_FREE;
        if (came < 0) a->refused = 1u;
    }
}

/* Its place may be used: it has been read to its last sector, or passed by. */
static int ndsLoadAheadDone(const NdsLoadAhead *a, const NdsLoadAheadPiece *p)
{
    return (p->state == NDS_LOAD_AHEAD_FREE) ||
           ((p->state == NDS_LOAD_AHEAD_HERE) &&
            ((p->taken + NDS_LOAD_AHEAD_SECTOR > p->bytes) ||
             ((int16_t)(a->last - p->order) >= NDS_LOAD_AHEAD_PASSED)));
}

static int ndsLoadAheadOver(const NdsLoadAheadPiece *p, const uint8_t *from,
                            const uint8_t *to)
{
    return (p->state != NDS_LOAD_AHEAD_FREE) && (p->at < to) &&
           (from < p->at + p->bytes);
}

/* Room for the next piece, behind the last one or from the start again. NULL:
 * what lies there is still wanted. */
static uint8_t *ndsLoadAheadPlace(NdsLoadAhead *a, uint32_t bytes)
{
    uint8_t *at = a->head;
    uint32_t i;

    if (bytes > (uint32_t)(a->top - at)) at = a->base;
    if (bytes > (uint32_t)(a->top - at)) return NULL;
    for (i = 0u; i < NDS_LOAD_AHEAD_PIECES; i++)
    {
        if (ndsLoadAheadOver(&a->pieces[i], at, at + bytes) &&
            !ndsLoadAheadDone(a, &a->pieces[i]))
            return NULL;
    }
    for (i = 0u; i < NDS_LOAD_AHEAD_PIECES; i++)
    {
        if (ndsLoadAheadOver(&a->pieces[i], at, at + bytes))
            a->pieces[i].state = NDS_LOAD_AHEAD_FREE;
    }
    return at;
}

/* A row for the next piece: a free one, or the oldest that is done with. */
static NdsLoadAheadPiece *ndsLoadAheadSlot(NdsLoadAhead *a)
{
    NdsLoadAheadPiece *oldest = NULL;
    uint32_t i;

    for (i = 0u; i < NDS_LOAD_AHEAD_PIECES; i++)
    {
        NdsLoadAheadPiece *p = &a->pieces[i];

        if (p->state == NDS_LOAD_AHEAD_FREE) return p;
        if (ndsLoadAheadDone(a, p) &&
            ((oldest == NULL) || ((int16_t)(p->order - oldest->order) < 0)))
            oldest = p;
    }
    return oldest;
}

/* As much of the list as there is room for is under way. */
static void ndsLoadAheadGoOn(NdsLoadAhead *a)
{
    while (a->row < a->row_count)
    {
        const uint32_t row = a->rows[a->row];
        const uint32_t offset = NDS_LOAD_AHEAD_ROW_SECTOR(row) *
                                NDS_LOAD_AHEAD_SECTOR + a->row_done;
        uint32_t bytes = NDS_LOAD_AHEAD_ROW_COUNT(row) * NDS_LOAD_AHEAD_SECTOR;
        uint32_t line = 0u;
        NdsLoadAheadPiece *p;
        uint8_t *at;

        if (bytes <= a->row_done)
        {
            a->row++;
            a->row_done = 0u;
            continue;
        }
        bytes -= a->row_done;
        if (bytes > NDS_LOAD_AHEAD_PIECE) bytes = NDS_LOAD_AHEAD_PIECE;
        while ((line < NDS_LOAD_AHEAD_LINES) && ((a->busy >> line) & 1u)) line++;
        if (line == NDS_LOAD_AHEAD_LINES) return;
        p = ndsLoadAheadSlot(a);
        if (p == NULL) return;
        at = ndsLoadAheadPlace(a, bytes);
        if (at == NULL) return;
        a->row_done += bytes;
        /* Not where the card has refused something, and not behind the ROM. */
        if (!ndsAudioStorageReadAhead(&a->lines[line], offset, at, bytes)) continue;
        *p = (NdsLoadAheadPiece){
            .offset = offset, .bytes = bytes, .at = at, .order = a->order++,
            .state = NDS_LOAD_AHEAD_COMING, .line = (uint8_t)line
        };
        a->busy |= 1u << line;
        a->head = at + bytes;
        gNdsLoadAheadBytes += bytes;
    }
}

/* What the scene reads itself need not come by the list any more: a row's
 * first sectors, or the whole of it. (A file's header alone does not count: the
 * file is read from its start again.) */
static void ndsLoadAheadPass(NdsLoadAhead *a, uint32_t offset, uint32_t bytes)
{
    const uint32_t first = offset / NDS_LOAD_AHEAD_SECTOR;
    const uint32_t end = (offset + bytes + NDS_LOAD_AHEAD_SECTOR - 1u) /
                         NDS_LOAD_AHEAD_SECTOR;
    uint32_t i;

    for (i = a->row; i < a->row_count; i++)
    {
        const uint32_t row = a->rows[i];
        const uint32_t sector = NDS_LOAD_AHEAD_ROW_SECTOR(row);
        const uint32_t count = NDS_LOAD_AHEAD_ROW_COUNT(row);

        if ((sector < first) || (sector >= end) || (count == 0u)) continue;
        if (sector + count <= end)
        {
            a->rows[i] = sector;
            if (i == a->row) a->row_done = 0u;
        }
        else if (bytes >= NDS_LOAD_AHEAD_PIECE)
        {
            const uint32_t less = end - sector;

            a->rows[i] = (sector + less) | ((count - less) << 19);
            if (i == a->row)
            {
                const uint32_t gone = less * NDS_LOAD_AHEAD_SECTOR;

                a->row_done = (a->row_done > gone) ? a->row_done - gone : 0u;
            }
        }
    }
}

static NdsLoadAheadPiece *ndsLoadAheadFind(NdsLoadAhead *a, uint32_t offset)
{
    uint32_t i;

    for (i = 0u; i < NDS_LOAD_AHEAD_PIECES; i++)
    {
        NdsLoadAheadPiece *p = &a->pieces[i];

        if ((p->state != NDS_LOAD_AHEAD_FREE) &&
            (offset - p->offset < p->bytes))
            return p;
    }
    return NULL;
}

#if defined(NDS_LAB_FOURCPU_WORDS) && NDS_LAB_FOURCPU_WORDS
static void ndsLabLoadAheadSqueezeNow(void);
#endif

uint32_t ndsLoadAheadTake(uint32_t offset, void *to, uint32_t bytes)
{
    NdsLoadAhead *a = sLoadAhead;
    NdsLoadAheadPiece *p;
    uint32_t end;

    if (a == NULL) return 0u;
#if defined(NDS_LAB_FOURCPU_WORDS) && NDS_LAB_FOURCPU_WORDS
    ndsLabLoadAheadSqueezeNow();
    a = sLoadAhead;
    if (a == NULL) return 0u;
#endif
    ndsLoadAheadCollect(a);
    if (a->refused != 0u)
    {
        ndsLoadAheadEnd();
        return 0u;
    }
    p = ndsLoadAheadFind(a, offset);
    if (p == NULL)
    {
        /* The scene may have caught up with the list. */
        ndsLoadAheadGoOn(a);
        p = ndsLoadAheadFind(a, offset);
    }
    if (p == NULL)
    {
        ndsLoadAheadPass(a, offset, bytes);
        gNdsLoadAheadMissed += bytes;
        return 0u;
    }
    if (p->state == NDS_LOAD_AHEAD_COMING)
    {
        const uint32_t start = (uint32_t)tickGetCount();

        gNdsLoadAheadWaits++;
        /* Until it is here; or the card has refused one, and the ARM7 leaves
         * the others too; or it was lost on the way, and the ARM7 has nothing
         * to do. */
        do ndsLoadAheadCollect(a);
        while ((p->state == NDS_LOAD_AHEAD_COMING) &&
               (((uint32_t)tickGetCount() - start < ticksFromUsec(500000u)) ||
                !ndsAudioStorageIdles()));
        gNdsAudioStorageWaitTicks64 += (uint32_t)tickGetCount() - start;
        if (p->state != NDS_LOAD_AHEAD_HERE)
        {
            ndsLoadAheadEnd();
            return 0u;
        }
    }
    offset -= p->offset;
    if (bytes > p->bytes - offset) bytes = p->bytes - offset;
    memcpy(to, p->at + offset, bytes);
    end = offset + bytes;
    if (end > p->taken) p->taken = end;
    if ((int16_t)(p->order - a->last) > 0) a->last = p->order;
    gNdsLoadAheadTaken += bytes;
    ndsLoadAheadGoOn(a);
    return bytes;
}

uint32_t ndsLoadAheadMissing(uint32_t offset, uint32_t bytes)
{
    const NdsLoadAhead *a = sLoadAhead;
    uint32_t i;

    if (a == NULL) return bytes;
    for (i = 0u; i < NDS_LOAD_AHEAD_PIECES; i++)
    {
        const NdsLoadAheadPiece *p = &a->pieces[i];

        if ((p->state != NDS_LOAD_AHEAD_FREE) && (p->offset - offset < bytes))
            bytes = p->offset - offset;
    }
    return bytes;
}

/* The ARM7 has left the list, and every line is answered: a piece has come, or
 * it never will. */
static void ndsLoadAheadStop(NdsLoadAhead *a)
{
    if (a->busy == 0u) return;
    gNdsLoadAheadStops++;
#if defined(NDS_LAB_FOURCPU_WORDS) && NDS_LAB_FOURCPU_WORDS
    if (gNdsLabLoadAheadNoStop != 0u) return;
    const uint32_t start = (uint32_t)tickGetCount();
#endif
    ndsAudioStorageStopAhead();
#if defined(NDS_LAB_FOURCPU_WORDS) && NDS_LAB_FOURCPU_WORDS
    const uint32_t ticks = (uint32_t)tickGetCount() - start;
    gNdsLabLoadAheadStopTicks += ticks;
    if (ticks > gNdsLabLoadAheadStopTicksMax) gNdsLabLoadAheadStopTicksMax = ticks;
#endif
    ndsLoadAheadCollect(a);
    if (a->busy != 0u)
    {
        uint32_t i;

        /* Without an answer now: the request never came to the ARM7. */
        for (i = 0u; i < NDS_LOAD_AHEAD_PIECES; i++)
        {
            if (a->pieces[i].state == NDS_LOAD_AHEAD_COMING)
                a->pieces[i].state = NDS_LOAD_AHEAD_FREE;
        }
        a->busy = 0u;
    }
}

/* An allocation reaches to `need`. */
static NDS_COLD uint8_t *ndsLoadAheadYield(uint8_t *need)
{
    NdsLoadAhead *a = sLoadAhead;
    uint8_t *base = (uint8_t *)(((uintptr_t)need + NDS_LOAD_AHEAD_SLACK + 31u) &
                                ~(uintptr_t)31u);
    uint16_t left[NDS_LOAD_AHEAD_LINES];
    uint32_t count = 0u;
    uint32_t i;

    if (a == NULL) return NULL;
    if ((base >= a->top) || ((uint32_t)(a->top - base) < NDS_LOAD_AHEAD_LAST))
    {
        ndsLoadAheadStop(a);
        sLoadAhead = NULL;
        return NULL;
    }
    for (i = 0u; i < NDS_LOAD_AHEAD_PIECES; i++)
    {
        const NdsLoadAheadPiece *p = &a->pieces[i];

        if ((p->state == NDS_LOAD_AHEAD_COMING) && (p->at < base)) break;
    }
    if (i < NDS_LOAD_AHEAD_PIECES)
    {
        /* Those that lie higher go on, in their order. */
        for (i = 0u; i < NDS_LOAD_AHEAD_PIECES; i++)
        {
            NdsLoadAheadPiece *p = &a->pieces[i];
            uint32_t k;

            if ((p->state != NDS_LOAD_AHEAD_COMING) || (p->at < base)) continue;
            for (k = count++; (k != 0u) &&
                 ((int16_t)(p->order - a->pieces[left[k - 1u]].order) < 0); k--)
                left[k] = left[k - 1u];
            left[k] = (uint16_t)i;
        }
        ndsLoadAheadStop(a);
        for (i = 0u; i < count; i++)
        {
            NdsLoadAheadPiece *p = &a->pieces[left[i]];

            if ((p->state == NDS_LOAD_AHEAD_FREE) && (a->refused == 0u) &&
                ndsAudioStorageReadAhead(&a->lines[p->line], p->offset, p->at,
                                         p->bytes))
            {
                p->state = NDS_LOAD_AHEAD_COMING;
                a->busy |= 1u << p->line;
            }
        }
    }
    for (i = 0u; i < NDS_LOAD_AHEAD_PIECES; i++)
    {
        if (a->pieces[i].at < base) a->pieces[i].state = NDS_LOAD_AHEAD_FREE;
    }
    a->base = base;
    if (a->head < base) a->head = base;
    return base;
}

void ndsLoadAheadEnd(void)
{
    NdsLoadAhead *a = sLoadAhead;

    if (a == NULL) return;
    ndsLoadAheadStop(a);
    sLoadAhead = NULL;
    ndsTaskmanElasticTopReturn();
}

/* The lists made one, phase after phase. In most phases a load reads all that
 * one fighter needs and then the next one's; where it takes them in turns, so do
 * their rows. What two of them name in one phase is read once. */
static NDS_COLD void ndsLoadAheadMerge(NdsLoadAhead *a,
                                       const uint32_t *const *lists,
                                       uint32_t count, uint32_t turns)
{
    uint32_t at[NDS_LOAD_AHEAD_KEYS] = { 0u };
    uint32_t phase;

    for (phase = 0u; phase < NDS_LOAD_AHEAD_PHASES; phase++)
    {
        const uint32_t first = a->row_count;
        uint32_t idle = 0u;
        uint32_t i = 0u;

        while (idle < count)
        {
            const uint32_t *list = lists[i];

            if ((at[i] < list[0]) &&
                (NDS_LOAD_AHEAD_ROW_PHASE(list[1u + at[i]]) <= phase))
            {
                const uint32_t row = list[1u + at[i]++] & 0x7ffffffu;
                uint32_t k = first;

                while ((k < a->row_count) && (a->rows[k] != row)) k++;
                if ((k == a->row_count) && (k < NDS_LOAD_AHEAD_ROWS))
                    a->rows[a->row_count++] = row;
                idle = 0u;
                if (((turns >> phase) & 1u) == 0u) continue;
            }
            else
                idle++;
            i = (i + 1u) % count;
        }
    }
}

/* The lists of `keys` out of loads.bin, by way of the buffer they are for, and
 * from them the rows. 0: there are none. */
static NDS_COLD uint32_t ndsLoadAheadRead(NdsLoadAhead *a, const uint16_t *keys,
                                          uint32_t count)
{
    static int file = -1;
    NitroRom *rom = nitroromGetSelf();
    const NdsLoadAheadHead *head = (const NdsLoadAheadHead *)(void *)a->base;
    const uint32_t *rows_of = (const uint32_t *)(const void *)(head + 1);
    const uint32_t *lists[NDS_LOAD_AHEAD_KEYS];
    uint32_t *words = (uint32_t *)(void *)a->base;
    uint32_t found = 0u;
    uint32_t size;
    uint32_t used;
    uint32_t i;

    if (file < 0) file = ndsAudioStorageFindFile("loads.bin");
    if ((rom == NULL) || (file < 0) || (file >= rom->num_files)) return 0u;
    size = nitroromGetFileSize(rom, (uint16_t)file) & ~3u;
    used = (size < 1024u) ? size : 1024u;
    if ((used < sizeof(*head)) ||
        !nitroromReadFile(rom, (uint16_t)file, 0u, words, used) ||
        (head->magic != NDS_LOAD_AHEAD_MAGIC) ||
        (head->files != rom->num_files) ||
        (head->sector != nitroromGetFileOffset(rom, (uint16_t)file) /
                         NDS_LOAD_AHEAD_SECTOR) ||
        (head->lists > 1024u))
        return 0u;
    if (sizeof(*head) + head->lists * 4u > used)
    {
        const uint32_t more = sizeof(*head) + head->lists * 4u - used;

        if ((used + more > size) ||
            !nitroromReadFile(rom, (uint16_t)file, used, words + used / 4u, more))
            return 0u;
        used += more;
    }
    words += used / 4u;
    for (i = 0u; i < count; i++)
    {
        uint32_t k = 0u;
        uint32_t at;
        uint32_t n;

        while ((k < i) && (keys[k] != keys[i])) k++;
        if (k != i) continue;           /* two of the same fighter */
        for (k = 0u; (k < head->lists) && ((rows_of[k] >> 16) != keys[i]); k++) {}
        if (k == head->lists) continue; /* no list: as ever */
        at = (rows_of[k] & 0xffffu) * 4u;
        n = (at < size) ? size - at : 0u;
        if (n > NDS_LOAD_AHEAD_SECTOR) n = NDS_LOAD_AHEAD_SECTOR;
        if ((n < 4u) || !nitroromReadFile(rom, (uint16_t)file, at, words, n) ||
            (words[0] > NDS_LOAD_AHEAD_ROWS) || (4u + words[0] * 4u > size - at))
            continue;
        if ((4u + words[0] * 4u > n) &&
            !nitroromReadFile(rom, (uint16_t)file, at + n, words + n / 4u,
                              4u + words[0] * 4u - n))
            continue;
        lists[found++] = words;
        words += 1u + words[0];
        if ((uint8_t *)(words + 1u + NDS_LOAD_AHEAD_ROWS) > a->top) break;
    }
    if (found != 0u) ndsLoadAheadMerge(a, lists, found, head->turns);
    return a->row_count;
}

NDS_COLD void ndsLoadAheadBegin(const uint16_t *keys, uint32_t count)
{
    uint32_t bytes = NDS_LOAD_AHEAD_BYTES;
    uint8_t *base;
    NdsLoadAhead *a;

    ndsLoadAheadEnd();
    gNdsLoadAheadBytes = 0u;
    gNdsLoadAheadTaken = 0u;
    gNdsLoadAheadWaits = 0u;
    gNdsLoadAheadMissed = 0u;
    gNdsLoadAheadStops = 0u;
    if (count > NDS_LOAD_AHEAD_KEYS) count = NDS_LOAD_AHEAD_KEYS;
    while ((base = ndsTaskmanElasticTopLend(bytes, NDS_LOAD_AHEAD_KEEP,
                                            ndsLoadAheadYield)) == NULL)
    {
        bytes -= NDS_LOAD_AHEAD_STEP;
        if (bytes < NDS_LOAD_AHEAD_LEAST) return;
    }
    a = (NdsLoadAhead *)(void *)(base + bytes - sizeof(*a));
    memset(a, 0, sizeof(*a));
    a->base = base;
    a->head = base;
    a->top = (uint8_t *)a;
    /* Without them a load is what it was. */
    gNdsCardOptional++;
    bytes = ndsLoadAheadRead(a, keys, count);
    gNdsCardOptional--;
    if (bytes == 0u)
    {
        ndsTaskmanElasticTopReturn();
        return;
    }
    sLoadAhead = a;
    ndsLoadAheadGoOn(a);
}

#if defined(NDS_LAB_FOURCPU_WORDS) && NDS_LAB_FOURCPU_WORDS
void *ndsLabTaskmanReach(uint8_t *to);
void ndsLabTaskmanUnreach(void *was, uint8_t *lent);

/* An allocation reaches some way into the buffer, by the way every allocation
 * goes. Its owner writes to all of it at once, and it is looked at again when
 * the ARM7 would long have written whatever it had been asked for. Then the
 * heap is as it was, and the memory is lent again. */
static NDS_COLD void ndsLabLoadAheadSqueezeNow(void)
{
    static uint32_t calls;
    static uint32_t random = 1u;
    NdsLoadAhead *a = sLoadAhead;
    uint8_t *const from = a->base;
    uint32_t *at;
    uint32_t start;
    uint32_t words;
    uint32_t caught = 0u;
    uint32_t i;
    void *was;

    if ((gNdsLabLoadAheadSqueeze == 0u) ||
        ((++calls % gNdsLabLoadAheadSqueeze) != 0u) ||
        ((uint32_t)(a->top - from) < NDS_LOAD_AHEAD_LEAST / 2u))
        return;
    random = random * 1664525u + 1013904223u;
    words = 8u + (random >> 9) % (((uint32_t)(a->top - from) -
                                   NDS_LOAD_AHEAD_LAST - 2u *
                                   NDS_LOAD_AHEAD_SLACK) / 4u);
    for (i = 0u; i < NDS_LOAD_AHEAD_PIECES; i++)
    {
        const NdsLoadAheadPiece *p = &a->pieces[i];

        /* It is written now, not only asked for. */
        if ((p->state == NDS_LOAD_AHEAD_COMING) &&
            (p->at < from + words * 4u) &&
            (ndsAudioStorageAheadPoll(&a->lines[p->line]) == 0))
            caught = 1u;
    }
    was = ndsLabTaskmanReach(from + words * 4u);
    if (was == NULL) return;
    at = (uint32_t *)(void *)from;
    for (i = 0u; i < words; i++) at[i] = random ^ i;
    DC_FlushRange(from, words * 4u);
    start = (uint32_t)tickGetCount();
    while ((uint32_t)tickGetCount() - start < ticksFromUsec(60000u)) {}
    DC_InvalidateRange(from, words * 4u);
    for (i = 0u; i < words; i++)
    {
        if (at[i] != (random ^ i)) gNdsLabLoadAheadSpoiled++;
    }
    gNdsLabLoadAheadSqueezes++;
    gNdsLabLoadAheadCaught += caught;
    a = sLoadAhead;
    ndsLabTaskmanUnreach(was, (a != NULL) ? from : NULL);
    if (a != NULL) a->base = from;
}
#endif
