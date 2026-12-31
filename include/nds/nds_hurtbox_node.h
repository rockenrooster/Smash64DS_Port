/* A fighter's joint as the hit search's kernel composes it. */

#ifndef SSB64_NDS_HURTBOX_NODE_H
#define SSB64_NDS_HURTBOX_NODE_H

#include <stdint.h>

#include <ft/fighter.h>

typedef struct NDSHbNode
{
    int32_t at[3];      /* from the root, Q12 */
    int32_t r[3][3];    /* the joint's rows, Q14 */
    const DObj *dobj;
} NDSHbNode;

/* The root's translation and uniform scale, which its nodes leave out. */
typedef struct NDSHbRoot
{
    int32_t at[3];      /* Q12 */
    int32_t scale;      /* Q14, below four: past a signed halfword from two on */
} NDSHbRoot;

/* `dobj`'s node from its parent's, or the root's own (parent NULL) with *root
 * (src/nds/nds_hurtbox_arm.s). `lock` is fp->is_use_animlocks. 0: a value is
 * outside the guards. The sine table's DTCM half must have been filled. */
int ndsHbNodeMake(NDSHbNode *node, const NDSHbNode *parent, const DObj *dobj,
                  const FTParts *parts, sb32 lock, NDSHbRoot *root);

/* A mirrored axis of the root (Mr. Game & Watch turns so) has its row the other
 * way round; the size is without the sign. */
static inline void ndsHbNodeMirror(NDSHbNode *node, const DObj *root)
{
    s32 bits[3];
    u32 c;

    __builtin_memcpy(bits, &root->scale.vec.f, sizeof(bits));
    if ((bits[0] | bits[1] | bits[2]) >= 0)
    {
        return;
    }
    for (c = 0u; c < 3u; c++)
    {
        if (bits[c] < 0)
        {
            node->r[c][0] = -node->r[c][0];
            node->r[c][1] = -node->r[c][1];
            node->r[c][2] = -node->r[c][2];
        }
    }
}

#endif
