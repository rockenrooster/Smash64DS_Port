/* THE 3D ENGINE'S COMMANDS AS WORDS (2026-12-22).
 *
 * Every geometry command goes out through here as words of the command FIFO: one
 * word with the command, then its parameters. Outside a queued frame the words
 * go straight to the FIFO, as a write to the command's own port would. While a
 * battle frame is recorded (ndsGxsRecordBegin) they go into its buffer instead,
 * and a list that already lies in memory -- a fighter's, a stage layer's -- is
 * named where it stands between them (ndsGxsCall). The finished frame is sent
 * later, by one chain of DMA transfers, when the frame before it has been swapped
 * in (nds_platform.c, THE FRAME QUEUE).
 *
 * So a frame is drawn as soon as its tick has run, whatever the engine and the
 * screen are doing, and a quiet frame's time is there for the next heavy one.
 *
 * What a draw must keep to: it never reads the engine back; a list it named is
 * not written again before the next frame's draw; and a texture or palette it
 * used may be on the screen until two more frames have been drawn. */
#ifndef NDS_GX_STREAM_H
#define NDS_GX_STREAM_H

#include <stdint.h>

/* Command numbers (GBATEK 0x10-0x72). */
#define NDS_GX_CMD_MTX_MODE      0x10u
#define NDS_GX_CMD_MTX_PUSH      0x11u
#define NDS_GX_CMD_MTX_POP       0x12u
#define NDS_GX_CMD_MTX_STORE     0x13u
#define NDS_GX_CMD_MTX_RESTORE   0x14u
#define NDS_GX_CMD_MTX_IDENTITY  0x15u
#define NDS_GX_CMD_MTX_LOAD4X4   0x16u
#define NDS_GX_CMD_MTX_LOAD4X3   0x17u
#define NDS_GX_CMD_MTX_MULT4X4   0x18u
#define NDS_GX_CMD_MTX_MULT4X3   0x19u
#define NDS_GX_CMD_MTX_SCALE     0x1bu
#define NDS_GX_CMD_COLOR         0x20u
#define NDS_GX_CMD_NORMAL        0x21u
#define NDS_GX_CMD_TEXCOORD      0x22u
#define NDS_GX_CMD_VTX16         0x23u
#define NDS_GX_CMD_VTX10         0x24u
#define NDS_GX_CMD_VTX_XY        0x25u
#define NDS_GX_CMD_POLY_ATTR     0x29u
#define NDS_GX_CMD_TEXIMAGE      0x2au
#define NDS_GX_CMD_PLTT          0x2bu
#define NDS_GX_CMD_DIF_AMB       0x30u
#define NDS_GX_CMD_SPE_EMI       0x31u
#define NDS_GX_CMD_LIGHT_VECTOR  0x32u
#define NDS_GX_CMD_LIGHT_COLOR   0x33u
#define NDS_GX_CMD_BEGIN         0x40u
#define NDS_GX_CMD_END           0x41u
#define NDS_GX_CMD_SWAP          0x50u
#define NDS_GX_CMD_VIEWPORT      0x60u

#if defined(ARM9)

typedef struct NDSGxStream
{
    volatile uint32_t *at;      /* where the next word goes */
    uint32_t step;              /* bytes to the word after it: 4, or 0 at the
                                   FIFO, which is a single port */
    volatile uint32_t *limit;   /* past it, what is recorded is sent ahead */
} NDSGxStream;
extern NDSGxStream gNdsGxs;
/* The buffer is full: what it holds goes ahead of its frame's end, and the
 * recording goes on from its start. Without a recording every corner comes here, and
 * now and then it is a look at the engine's queue (ndsGxsLook). */
void ndsGxsSpill(void);

static inline __attribute__((always_inline)) volatile uint32_t *
ndsGxsNext(volatile uint32_t *p, uint32_t step)
{
    return (volatile uint32_t *)((volatile uint8_t *)p + step);
}

/* A command of one parameter: writes the command, returns the parameter's
 * place. (A command without parameters takes a 0 there: a word of NOPs.) */
static inline __attribute__((always_inline)) volatile uint32_t *
ndsGxsParam(uint32_t command)
{
    volatile uint32_t *const p = gNdsGxs.at;
    const uint32_t step = gNdsGxs.step;
    volatile uint32_t *const param = ndsGxsNext(p, step);

    *p = command;
    gNdsGxs.at = ndsGxsNext(param, step);
    return param;
}

/* One word: a command whose parameters follow the same way, or one of them. */
static inline __attribute__((always_inline)) void ndsGxsPut(uint32_t word)
{
    volatile uint32_t *const p = gNdsGxs.at;

    *p = word;
    gNdsGxs.at = ndsGxsNext(p, gNdsGxs.step);
}

static inline __attribute__((always_inline)) void ndsGxs1(uint32_t command,
                                                          uint32_t word)
{
    *ndsGxsParam(command) = word;
}

/* The viewport, outside the last list's Begin and End as GBATEK asks for it (most
 * lists have their End, a few leave it to who comes next). */
static inline __attribute__((always_inline)) void ndsGxsViewport(uint32_t corners)
{
    ndsGxs1(NDS_GX_CMD_END, 0u);
    ndsGxs1(NDS_GX_CMD_VIEWPORT, corners);
}

static inline __attribute__((always_inline)) void
ndsGxs2(uint32_t command, uint32_t first, uint32_t second)
{
    const uint32_t step = gNdsGxs.step;
    volatile uint32_t *p = gNdsGxs.at;

    *p = command;
    p = ndsGxsNext(p, step);
    *p = first;
    p = ndsGxsNext(p, step);
    *p = second;
    gNdsGxs.at = ndsGxsNext(p, step);
}

/* A corner's 4.12 position: x and y in one word, z. Every corner looks at the
 * room left; what is written between two of them -- matrices, a texture, polygon
 * state -- fits what the limit keeps free (NDS_GXS_SLACK). */
static inline __attribute__((always_inline)) void NDS_GX_VERTEX16(uint32_t xy,
                                                                  uint32_t z)
{
    ndsGxs2(NDS_GX_CMD_VTX16, xy, z);
    if (__builtin_expect(gNdsGxs.at > gNdsGxs.limit, 0))
    {
        ndsGxsSpill();
    }
}

/* A textured corner in one packed word and its parameters: `command` is its
 * colour's or its normal's. */
static inline __attribute__((always_inline)) void
ndsGxsCornerTwo(uint32_t command, uint32_t word, uint32_t texcoord,
                uint32_t xy, uint32_t z)
{
    const uint32_t step = gNdsGxs.step;
    volatile uint32_t *p = gNdsGxs.at;

    *p = command | (NDS_GX_CMD_TEXCOORD << 8) | (NDS_GX_CMD_VTX16 << 16);
    p = ndsGxsNext(p, step);
    *p = word;
    p = ndsGxsNext(p, step);
    *p = texcoord;
    p = ndsGxsNext(p, step);
    *p = xy;
    p = ndsGxsNext(p, step);
    *p = z;
    p = ndsGxsNext(p, step);
    gNdsGxs.at = p;
    if (__builtin_expect(p > gNdsGxs.limit, 0))
    {
        ndsGxsSpill();
    }
}

static inline __attribute__((always_inline)) void
ndsGxsCorner(uint32_t color, uint32_t texcoord, uint32_t xy, uint32_t z)
{
    ndsGxsCornerTwo(NDS_GX_CMD_COLOR, color, texcoord, xy, z);
}

/* A corner with one word before its position, a colour, normal or texture
 * coordinate (`command`), in one packed word and its parameters. */
static inline __attribute__((always_inline)) void
ndsGxsCornerOne(uint32_t command, uint32_t word, uint32_t xy, uint32_t z)
{
    const uint32_t step = gNdsGxs.step;
    volatile uint32_t *p = gNdsGxs.at;

    *p = command | (NDS_GX_CMD_VTX16 << 8);
    p = ndsGxsNext(p, step);
    *p = word;
    p = ndsGxsNext(p, step);
    *p = xy;
    p = ndsGxsNext(p, step);
    *p = z;
    p = ndsGxsNext(p, step);
    gNdsGxs.at = p;
    if (__builtin_expect(p > gNdsGxs.limit, 0))
    {
        ndsGxsSpill();
    }
}

/* A command with `count` parameters. */
void ndsGxsWords(uint32_t command, const uint32_t *words, uint32_t count);
/* Whole command words, copied: the caller may write `words` again. */
void ndsGxsCopy(const uint32_t *words, uint32_t count);
/* ... and named where they lie, already written back to memory. At the FIFO this
 * starts their transfer (the last one is waited for first). */
void ndsGxsCall(const uint32_t *words, uint32_t count);
/* The words at `words` are about to change although this frame may have named
 * them: what was recorded is sent first, and has been read when this returns. */
void ndsGxsKeep(const uint32_t *words, uint32_t count);
/* Counts the frames recorded: a list named under this number is the frame's. */
uint32_t ndsGxsSerial(void);

/* DISP3DCNT and the alpha reference are no commands: the engine reads them when
 * it renders the frame. A recorded frame's take effect with its swap. */
uint32_t ndsGxsControl(void);
void ndsGxsSetControl(uint32_t control);
void ndsGxsSetAlphaRef(uint32_t reference);
/* Every picture from the next swap on is drawn with this alpha test, whatever the
 * draws set. Without the recorder these write the engine's own words, and it takes
 * them over at each retrace, for a picture that stands a second one as well. 0 ends
 * it: the engine has again what the draws have set. */
void ndsGxsKeepAlphaTest(uint32_t reference);

/* ---- the recorder's owner (nds_platform.c) ------------------------------- */

/* The buffer, NULL for none; the battle's heap lends it, or bank E. */
void ndsGxsSetBuffer(uint32_t *words, uint32_t count);
/* Its first `count` words from now on; the rest holds nothing any more. */
void ndsGxsShrinkBuffer(uint32_t count);
uint32_t ndsGxsHasBuffer(void);
/* Record from here, once the last chain has been sent. `behind`: the frame
 * recorded last is still to be shown, so the engine's control word is the one it
 * left, not the register's. */
void ndsGxsRecordBegin(uint32_t behind);
uint32_t ndsGxsRecording(void);
/* The next word goes to the FIFO itself: neither into a frame's buffer nor, as
 * between two frames, nowhere. */
uint32_t ndsGxsIsDirect(void);
/* The frame's last word is written; the chain waits. Until the next recording,
 * or ndsGxsDirect, a stray command goes nowhere: at the FIFO it would land inside
 * one of the chain's. */
void ndsGxsRecordEnd(void);
/* The chain to come ends its frame: SWAP_BUFFERS follows it, by itself, when the screen
 * is being drawn (nds_gx_stream.c). */
void ndsGxsRecordSwap(void);
/* Before a SWAP_BUFFERS written straight to the engine: until the screen is being drawn,
 * for the same reason. The swap is a retrace away in any case, and this ends before it. */
void ndsGxsAwaitScreen(void);
/* The FIFO again, once the last chain has been sent. */
void ndsGxsDirect(void);
/* The engine has stopped (nds_gx_engine.c). The rest of a frame that is written to it goes
 * nowhere, until ndsGxsDirect: it lacks the words before, even if it is back. */
void ndsGxsLoseFrame(void);
/* Before the processor writes to the engine itself: a word that finds the queue full halts
 * it on the bus, for good if the engine has stopped. Waits until at most `most` of the
 * queue's 256 places are taken. FALSE: the engine is off, and wants no words. */
uint32_t ndsGxsLook(uint32_t most);
/* Start the chain; TRUE while it is still on its way; while it or its frame's swap is;
 * wait for its end. */
void ndsGxsSend(void);
uint32_t ndsGxsSending(void);
uint32_t ndsGxsUnswapped(void);
void ndsGxsWaitSent(void);
/* Around what writes to the engine's ports or uses DMA 0 beside the stream, as
 * libnds does in every upload. A chain starts at a retrace, by the present thread,
 * wherever the main thread stands: Hold waits for the one under way and keeps the
 * next from starting, Release starts it if its time came. For the main thread. */
void ndsGxsHold(void);
void ndsGxsRelease(void);
/* A retrace has passed and the chain is still on its way: one that has not moved
 * for ten of them is given up (an engine waiting for words that will not come). */
void ndsGxsOverdue(void);
/* What the last chain took, from its start to its last transfer. */
uint32_t ndsGxsSendTicks(void);
/* End recording and send at once, to its end: what comes next is not queued. */
void ndsGxsFlush(void);
void ndsGxsRecordedControl(uint32_t *control, uint32_t *alpha_ref);

/* Lab: frames recorded, their words, the most of a frame, their segments, the
 * most of a frame, spills, spills for a list used twice, stray commands. */
extern volatile uint32_t gNdsGxsCount[8];

#endif /* ARM9 */
#endif /* NDS_GX_STREAM_H */
