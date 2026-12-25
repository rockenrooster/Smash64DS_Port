/* The stage GX program, format 13: a stage as a constant geometry command
 * list. scripts/stages/compile_nds_stage_gx.py writes it (read its header
 * first), src/nds/nds_stage_gx.exec.inc loads and sends it, and
 * src/port/renderer_adapter_stage_live.c keeps its camera and moving worlds
 * current. */

#ifndef NDS_STAGE_GX_H
#define NDS_STAGE_GX_H

#include <stdint.h>

#define NDS_STAGE_GX_MAGIC 0x31505847u
#define NDS_STAGE_GX_VERSION 13u
#define NDS_STAGE_GX_NO_WORD 0xffffu
/* NDSStageGxPatch.dense: the corner's colour, else its texture coordinate. */
#define NDS_STAGE_GX_PATCH_COLOR 0x8000u

/* The file: this header, table_bytes of tables (the segment rows, the
 * binding rows, one u16 a run, the flows and their keys), the command words,
 * the patches. Each sum is
 * nds_word_sum.h's; source_sum is the packet's it was compiled from
 * (ndsStageGxSourceSum). */
typedef struct NDSStageGxHeader {
    uint32_t magic, version, gkind, source_sum;
    uint16_t segment_count, binding_count, run_count;
    uint16_t actor_segments;    /* the last ones: a ground actor each, a
                                 * binding and a run a drawable */
    uint32_t word_count, patch_count, table_bytes, table_sum, patch_sum;
    uint16_t flow_count, flow_key_count;
} NDSStageGxHeader;
typedef struct NDSStageGxSegment {
    uint16_t first_word, word_count; /* none: a layer that draws nothing */
    uint16_t camera_word;   /* the sixteen words of its camera matrix */
    uint16_t depth_word;    /* the painter depth its projection starts at;
                             * NO_WORD: a source-Z segment */
    uint16_t triangles;
    uint16_t alpha;         /* written at the load: 0x100 | the alpha test's
                             * reference, 0 without one */
    uint32_t sum;           /* of its words */
} NDSStageGxSegment;
typedef struct NDSStageGxBinding {
    uint16_t world_word;    /* the twelve words of its MTX_MULT_4x3 */
    uint16_t scale;         /* what its corners were divided by */
} NDSStageGxBinding;
/* A run that mixes two pictures, as two layers: the run's own words draw the
 * first, `second` the one over it, whose opacity is the mix. The source's
 * material script moves both; its keys stand NDS_STAGE_GX_FLOW_STEP ticks
 * apart, one more for the loop's end. */
#define NDS_STAGE_GX_FLOW_STEP 8u
typedef struct NDSStageGxFlow {
    uint16_t run;
    uint16_t second;            /* the second layer's POLYGON_ATTR,
                                 * TEXIMAGE_PARAM and PLTT_BASE words */
    uint16_t shift[2];          /* each layer's MTX_TRANS: S, T */
    uint16_t period;            /* ticks */
    uint8_t material;           /* the packet's, whose frame it is at */
    uint8_t first_key;
    uint32_t polygon;           /* written at the load: the second layer's
                                 * POLYGON_ATTR without its opacity */
} NDSStageGxFlow;
typedef struct NDSStageGxFlowKey {
    int16_t s[2], t[2];         /* each layer's shift, 1/16 texels */
    int16_t cover;              /* the second's POLY_ALPHA x 256 */
} NDSStageGxFlowKey;
/* A run whose picture or palette turns: what the frame looks at, and the
 * TEXIMAGE_PARAM and PLTT_BASE words of each. All of them are resident from the
 * scene's setup on. */
#define NDS_STAGE_GX_TURN_PICTURE 0u    /* the material's texture_id_curr */
#define NDS_STAGE_GX_TURN_PALETTE 1u    /* its palette_id */
typedef struct NDSStageGxTurnWords {
    uint32_t texture, palette;
} NDSStageGxTurnWords;
typedef struct NDSStageGxTurn {
    uint32_t *words;
    const NDSStageGxTurnWords *shown;
    const uint16_t *watch;      /* palette_id: the upper half of a float */
    uint16_t seen;
    uint8_t material, kind, count, pad[3];
} NDSStageGxTurn;
/* A colour or texture coordinate only the prepared stage knows (a material's
 * tile, an alpha ramp): written once, at the load. */
typedef struct NDSStageGxPatch {
    uint16_t word, dense;
} NDSStageGxPatch;

/* The battle's loaded program. No code reads words back through the cache:
 * every write goes past it (the ARM946E-S allocates a line on a read miss
 * only), so DMA0 finds them without a flush. */
typedef struct NDSStageGxProgram {
    uint32_t *words;
    const NDSStageGxSegment *segments;
    const NDSStageGxBinding *bindings;
    const uint16_t *run_words;  /* per run: its POLYGON_ATTR, TEXIMAGE_PARAM
                                 * and PLTT_BASE words */
    const NDSStageGxFlow *flows;
    const NDSStageGxFlowKey *flow_keys;
    uint32_t flow_count;
    uint32_t segment_mask;      /* the segments loaded and drawable */
    uint32_t whole;             /* every segment that draws is in the mask */
    uint32_t texture_serial;    /* gNdsStageTextureSerial its materials hold */
    uint32_t actor_segments;    /* NDSStageGxHeader's, 0 when none loaded */
} NDSStageGxProgram;
extern NDSStageGxProgram gNdsStageGxProgram;
/* Bumped when a texture a stage keeps for the battle is released. */
extern uint32_t gNdsStageTextureSerial;

/* Loads the active packet's program with `extra_bytes` of cached storage for
 * its owner beside it (*extra), its materials written. The segments drawable
 * from it, 0 when it has none or the heap is short. */
uint32_t ndsStageGxLoad(uint32_t extra_bytes, void **extra);
/* The runs of the prepared stage whose picture or palette turns, and how many
 * they show in all; and their rows and words, for the program that is loaded
 * (-> the rows: a run whose words stayed out has none). */
uint32_t ndsStageGxTurnCount(uint32_t *shown);
uint32_t ndsStageGxTurns(NDSStageGxTurn *turns, NDSStageGxTurnWords *words);
/* The battle's first stage draw was refused before it asked: this battle
 * draws its stage without a program. */
void ndsStageGxForgo(void);
/* Writes the materials again after gNdsStageTextureSerial moved and the stage
 * was prepared anew; FALSE drops the program. */
int32_t ndsStageGxRefreshMaterials(void);
/* A binding's runs reach the screen, or not (POLYGON_ATTR's two face bits). */
void ndsStageGxSetBindingHidden(uint32_t binding, int32_t hidden);
/* One of a ground actor's images: the material words that show it. */
typedef struct NDSStageGxActorFace {
    const void *image;
    uint32_t texture, palette;  /* TEXIMAGE_PARAM and PLTT_BASE */
} NDSStageGxActorFace;
#define NDS_STAGE_GX_ACTOR_FACES 3u     /* a Piranha Plant's mouth */
typedef struct NDSStageGxActorAsset {
    const void *data;           /* the actor's file */
    const void *palette;        /* ... and its palette, where another has it */
    uint32_t bytes;
} NDSStageGxActorAsset;
/* The ground actors' material, from the texture cache: written to the runs of
 * their `count` drawables, whose POLYGON_ATTR words and that word's opaque
 * value come back. -> the images they have, 0: a texture was refused. */
uint32_t ndsStageGxActorMaterial(uint32_t count, const NDSStageGxActorAsset *asset, uint32_t **polygons,
                                 uint32_t *opaque, NDSStageGxActorFace *faces);
/* The textures that material names are still the ones it was resolved to. */
int32_t ndsStageGxActorTextureStands(void);
/* One display GObj's segment: queued with a neighbour committed just before
 * it, else sent. */
void ndsStageGxCommit(uint32_t segment_index);
/* Sends what ndsStageGxCommit queued. Every geometry FIFO writer's DMA wait
 * does it too. */
void ndsStageGxKick(void);
extern uint32_t gNdsStageGxQueuedWords;
/* The display GObjs the stage is asked about before they draw, by their bit
 * (NDS_STAGE_SEGMENT_BLOOM_BIT): its own; and all of them while its words are
 * queued, which go before anything else draws, or its full packet stands. */
extern uint32_t gNdsStageHookBits;
/* The owner is between its first write of a frame and its last commit: the
 * program keeps its bytes (ndsStageGxYield). */
extern uint32_t gNdsStageGxInFrame;

#endif
