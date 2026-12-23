"""Blocks a list has side by side are copied into another as one by one they would be.

ndsFtrLeanBlocksCopy (nds_renderer_native_lean_lists.c) makes most of every new list: a hand or a face changes, the other
twenty roots come from the list before it, in one go. It is compiled from the source and copies random runs out of random
lists (packed commands with polygon IDs, shade sites, tint binds, texgen groups, textures; some with another look, with
tiles that moved, or from the store) into lists that hold something already. Every byte of the list, its tables and its
counters is compared with a model that copies one block by the definition: each index goes where its word goes."""
import re
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
LISTS = ROOT / 'src/nds/nds_renderer_native_lean_lists.c'
PREAMBLE = ROOT / 'src/nds/nds_renderer_preamble.c'
HEAD = r'''
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef int32_t s32;
#define TRUE 1
#define FALSE 0
#define NDS_FIGHTER_PACKET_COLD_CODE
#define NDS_FTR_LEAN_CTR(x) ((void)0)
#define NDS_RENDERER_POLY_ID_MASK 63u
#define NDS_RENDERER_NATIVE_PREAMBLE_LIGHT_VALID 2u
#define GL_TEXTURE 3
#define GL_MODELVIEW 2
#define REG2ID(r) r
#define MATRIX_CONTROL 0x10u
#define MATRIX_IDENTITY 0x15u
#define NDS_FIGHTER_PACKET_ROOT_MAX 32u
typedef struct { u32 flags, prim_color; s32 light_dir_x, light_dir_y, light_dir_z; } NDSRendererNativeFighterPreamble;
typedef struct { const NDSRendererNativeFighterPreamble *preamble; } NDSRendererNativeFighterRoot;
typedef struct { u32 texture_combine_count; s32 light_dir_x, light_dir_y, light_dir_z; } NDSRendererStats;
static u32 ndsFighterPacketLightWord(s32 x, s32 y, s32 z) { return ((u32)x * 7919u) ^ ((u32)y * 104729u) ^ (u32)z; }
static u32 ndsRendererMaterialColor15(u32 light, u32 color, u32 use, u32 modulate)
{ return ((light * 31u) ^ (color * (use + 3u)) ^ (modulate >> 3)) & 0x7fffu; }
static u32 ndsRendererClampDiffuseToMaterial(u32 d, u32 a, u32 color, u32 use, u32 modulate)
{ return (d ^ (a >> 1) ^ (color & use) ^ modulate) & 0x7fffu; }
static u32 ndsFtrLeanTintTileWords(const u32 rgb, u32 n, u32 *teximage, u32 *pltt)
{ (void)n; *teximage = rgb ^ 1u; *pltt = (rgb & 1u) ? 0xffffffffu : (rgb ^ 2u); return (rgb % 97u) != 0u; }
'''
MAIN = r'''
#define ROOTS 24u
typedef struct { NDSFighterPacket p; u32 words[8192]; NDSFtrLeanMat m; NDSRendererStats stats; } List;
static u32 rnd_state = 20261223u;
static u32 rnd(u32 n) { rnd_state = rnd_state * 1664525u + 1013904223u; return (u32)(((uint64_t)rnd_state * n) >> 32); }
static NDSRendererNativeFighterPreamble pres[ROOTS];
static NDSRendererNativeFighterRoot inputs[ROOTS];
static List held, base, by_run, by_root;
static u32 vtx10;       /* the round's lists have one word a corner position */

/* (Another look changes texture words only.) */
static u32 ndsFtrLeanLookApply(u32 *w, u32 n, const NDSFtrLeanLook *l)
{
    u32 i = 0u, k;

    while (i < n) {
        const u32 header = w[i++];
        for (k = 0u; k < 4u; k++) {
            const u32 op = (header >> (k * 8u)) & 0xffu;
            if (op == 0x2bu) w[i] ^= l->texture_count;
            i += sNdsFtrLeanGxParams[op];
        }
        i += ndsFtrLeanPackPad(header);
    }
    return TRUE;
}

/* One block, copied by the definition. */
static u32 model(List *l, u32 root, const NDSFtrLeanSource *source)
{
    const NDSFtrLeanBlockSrc *f = &source->from; const NDSFtrLeanRootRec *r = source->rec; NDSFighterPacket *p = &l->p;
    const NDSFighterPacketTexture *shows = source->look ? (const NDSFighterPacketTexture *)(const void *)(source->look + 1) : f->textures;
    const u32 len = (u32)r->end - r->start, to = l->m.pk.count, ids = (l->stats.texture_combine_count - r->combine_base) & 63u;
    u32 bound = source->look ? (1u << source->look->texture_count) - 1u : r->tex_mask, corners = p->texgen_site_count, i, k, t, a, b;
    NDSFighterPacket was = *p; NDSFtrLeanRootRec rec = *r;

    for (i = 0u; i < r->texgen_count; i++) corners += f->texgens[i].site_count;
    if (to + len > l->m.pk.capacity || p->site_count + r->site_count > NDS_FIGHTER_PACKET_SITE_MAX ||
        p->tint_bind_count + r->tint_count > NDS_FIGHTER_PACKET_TINT_BIND_MAX ||
        p->texgen_group_count + r->texgen_count > NDS_FIGHTER_PACKET_TEXGEN_GROUP_MAX || corners > NDS_FIGHTER_PACKET_TEXGEN_SITE_MAX) return FALSE;
    for (i = 0u; i < r->tint_count && f->old_tints; i++) if (!ndsFtrLeanTintBindNow(&f->tints[i], &a, &b)) return FALSE;
    rec.tex_mask = 0u;
    for (i = 0u; i < 32u; i++) if (bound >> i & 1u) {
        for (t = 0u; t < p->texture_count && p->textures[t].slot_plus1 != shows[i].slot_plus1; t++) {}
        if (t == NDS_FIGHTER_PACKET_TEXTURE_MAX) { *p = was; return FALSE; }
        if (t == p->texture_count) p->textures[p->texture_count++] = shows[i];
        rec.tex_mask |= 1u << t;
    }
    if (corners > ndsFtrLeanTexgenSiteRoom(p)) p->root_rec_count = 0u;
    for (i = 0u; i < len; i++) l->words[to + i] = f->words[r->start + i];
    if (source->look) ndsFtrLeanLookApply(&l->words[to], len, source->look);
    for (i = to; i < to + len;) {           /* polygon IDs, command by command */
        const u32 header = l->words[i++];
        for (k = 0u; k < 4u; k++) {
            const u32 op = header >> (8u * k) & 0xffu;
            if (op == 0x29u) l->words[i] = (l->words[i] & ~(63u << 24)) | ((((l->words[i] >> 24) + ids) & 63u) << 24);
            i += sNdsFtrLeanGxParams[op];
        }
        i += ndsFtrLeanPackPad(header);
    }
    rec.key = source->key; rec.start = (u16)to; rec.end = (u16)(to + len); rec.site_first = (u8)p->site_count;
    rec.tint_first = p->tint_bind_count; rec.texgen_first = p->texgen_group_count; rec.combine_base = (u8)(l->stats.texture_combine_count & 63u);
#define MOVED(index) ((u16)((index) - r->start + to))
    p->roots[root].seed_index = f->root->seed_index == NDS_FIGHTER_PACKET_INDEX_NONE ? f->root->seed_index : MOVED(f->root->seed_index);
    for (i = 0u; i < r->site_count; i++) {
        NDSFighterPacketShadeSite *s = &p->sites[p->site_count++];
        *s = f->sites[i]; s->index = MOVED(s->index); s->root = (u8)root;
    }
    for (i = 0u; i < r->tint_count; i++) {
        NDSFighterPacketTintBind *s = &p->tint_binds[p->tint_bind_count++];
        *s = f->tints[i]; s->tex_index = MOVED(s->tex_index); s->root = (u8)root;
        if (s->pal_index != NDS_FIGHTER_PACKET_INDEX_NONE) s->pal_index = MOVED(s->pal_index);
        if (f->old_tints) {
            ndsFtrLeanTintBindNow(s, &a, &b); l->words[s->tex_index] = a;
            if (s->pal_index != NDS_FIGHTER_PACKET_INDEX_NONE) l->words[s->pal_index] = b;
        }
    }
    for (i = 0u; i < r->texgen_count; i++) {
        NDSFighterPacketTexgenGroup *g = &p->texgen_groups[p->texgen_group_count++];
        *g = f->texgens[i]; g->root = (u8)root; g->first_site = p->texgen_site_count; if (g->reserved[1]) g->origin_s += to - r->start;
        for (k = 0u; k < g->site_count; k++) {
            NDSFighterPacketTexgenSite *s = &p->texgen_sites[p->texgen_site_count++];
            *s = f->texgen_sites[f->texgens[i].first_site + k]; s->index = MOVED(s->index);
        }
    }
    ndsFtrLeanRederiveSites(p, rec.site_first, r->site_count, inputs, p->tint_modulate);
    p->tint_bind_seen = (u8)(p->tint_bind_seen + r->tint_seen > 255u ? 255u : p->tint_bind_seen + r->tint_seen);
    if (r->flags & NDS_FTR_LEAN_ROOT_FENCE) p->needs_fence = 1u;
    if ((r->flags & NDS_FTR_LEAN_ROOT_LIT) && !l->m.light_written) {
        const NDSRendererNativeFighterPreamble *pre = inputs[root].preamble; const NDSRendererStats *st = &l->stats;
        p->light_root = (u8)root; p->light_valid = 1u; l->m.light_written = TRUE;
        l->words[p->light_index] = (pre && (pre->flags & NDS_RENDERER_NATIVE_PREAMBLE_LIGHT_VALID)) ?
            ndsFighterPacketLightWord(pre->light_dir_x, pre->light_dir_y, pre->light_dir_z) :
            ndsFighterPacketLightWord(st->light_dir_x, st->light_dir_y, st->light_dir_z);
    }
    l->m.pk.count = to + len; l->stats.texture_combine_count += r->combine_count;
    l->m.run_count += r->raw_runs + r->cross_runs; l->m.triangle_count += r->triangles; l->m.raw_triangles += r->raw_triangles;
    l->m.raw_reuse += r->raw_triangles - r->raw_runs; l->m.cross_triangles += r->cross_triangles; l->m.cross_reuse += r->cross_triangles - r->cross_runs;
    l->m.vertex_loads += r->vertex_loads; l->m.prepare_begin += r->prepare_begin; l->m.prepare_reuse += r->prepare_reuse;
    l->m.texture_binds += r->texture_binds; l->m.tint_binds += r->tint_binds;
    if (p->root_rec_count) ndsFtrLeanRootRecs(p)[root] = rec;
    return TRUE;
}

/* What a walk leaves in the list for one root. */
static void block(List *l, u32 r, u32 heavy)
{
    static const u8 ops[] = { 0x10, 0x11, 0x14, 0x15, 0x17, 0x20, 0x22, 0x23, 0x24, 0x29, 0x2a, 0x2b, 0x30, 0x40, 0x41 };
    NDSFighterPacket *p = &l->p;
    NDSFtrLeanRootRec *rec = &ndsFtrLeanRootRecs(p)[r];
    u32 commands = 4u + rnd(40u), i, k;

    ndsFtrLeanPackClose(&l->m.pk);
    memset(rec, 0, sizeof(*rec));
    rec->key = 1u + rnd(0xfffffffeu); rec->geo = rnd(0xffffffffu);
    rec->start = (u16)l->m.pk.count; rec->site_first = (u8)p->site_count; rec->tint_first = p->tint_bind_count;
    rec->texgen_first = p->texgen_group_count; rec->combine_base = (u8)(l->stats.texture_combine_count & 63u);
    p->roots[r].seed_index = NDS_FIGHTER_PACKET_INDEX_NONE;
    for (i = 0u; i < commands; i++) {
        const u32 any = ops[rnd(sizeof(ops))], op = (rnd(4u) != 0u) ? 0x20u + i % 3u * 2u : (any == 0x23u && vtx10) ? 0x24u : any;
        const u32 takes = sNdsFtrLeanGxParams[op], at = ndsFtrLeanPack(&l->m.pk, op, takes);
        for (k = 0u; k < takes; k++) l->words[at + k] = rnd(0xffffffffu);
        if (op == 0x17u && rnd(4u) != 0u) p->roots[r].seed_index = (u16)at;
        if (op == 0x30u && p->site_count < NDS_FIGHTER_PACKET_SITE_MAX - 1u) {
            NDSFighterPacketShadeSite *s = &p->sites[p->site_count++];
            s->index = (u16)at; s->root = (u8)r; s->use_material = (u8)rnd(2u); s->prim_from_root = (u8)rnd(2u);
            s->reserved[0] = (u8)rnd(2u); s->light_color_1 = rnd(0xffffffu); s->light_color_2 = rnd(0xffffffu);
            s->material_color = rnd(0xffffffu); rec->site_count++;
        }
        if (op == 0x2au && rnd(3u) == 0u && p->tint_bind_count < NDS_FIGHTER_PACKET_TINT_BIND_MAX - 1u) {
            NDSFighterPacketTintBind *t = &p->tint_binds[p->tint_bind_count++];
            t->tex_index = (u16)at; t->pal_index = rnd(2u) ? (u16)at : NDS_FIGHTER_PACKET_INDEX_NONE; t->root = (u8)r;
            t->prim_from_root = (u8)rnd(2u); t->rgb = rnd(0xffffffu); rec->tint_count++; rec->tint_seen++;
        }
    }
    for (i = rnd(heavy ? 4u : 2u); i != 0u && p->texgen_group_count < 30u; i--) {
        NDSFighterPacketTexgenGroup *g = &p->texgen_groups[p->texgen_group_count++];
        u32 n = rnd(6u);
        memset(g, 0, sizeof(*g)); g->scale_s = rnd(65536u); g->origin_s = rnd(4096u); g->origin_t = rnd(4096u);
        g->reserved[1] = (u8)rnd(2u); g->root = (u8)r; g->first_site = p->texgen_site_count;
        if ((u32)p->texgen_site_count + n > ndsFtrLeanTexgenSiteRoom(p)) n = 0u;
        g->site_count = (u16)n; rec->texgen_count++;
        while (n-- != 0u) {
            p->texgen_sites[p->texgen_site_count].index = (u16)(rec->start + rnd(l->m.pk.count - rec->start));
            p->texgen_sites[p->texgen_site_count++].dense_id = (u16)rnd(4096u);
        }
    }
    for (i = rnd(4u); i != 0u; i--) {
        const u32 slot = 1u + rnd(heavy ? 60u : 24u);
        for (k = 0u; k < p->texture_count && p->textures[k].slot_plus1 != slot; k++) {}
        if (k == NDS_FIGHTER_PACKET_TEXTURE_MAX) continue;
        if (k == p->texture_count) { p->textures[k].slot_plus1 = (u16)slot; p->textures[k].name = (u16)(slot * 5u);
            p->textures[k].key_generation = slot * 77u; p->texture_count++; }
        rec->tex_mask |= 1u << k;
    }
    ndsFtrLeanPackClose(&l->m.pk);
    rec->end = (u16)l->m.pk.count;
    rec->raw_runs = (u8)rnd(9u); rec->cross_runs = (u8)rnd(9u); rec->raw_triangles = (u16)(rec->raw_runs + rnd(90u));
    rec->cross_triangles = (u16)(rec->cross_runs + rnd(90u)); rec->triangles = (u16)rnd(200u); rec->vertex_loads = (u16)rnd(300u);
    rec->prepare_begin = (u8)rnd(9u); rec->prepare_reuse = (u8)rnd(9u); rec->texture_binds = (u8)rnd(9u);
    rec->tint_binds = (u8)rnd(9u); rec->combine_count = (u8)rnd(12u); if (rnd(9u) == 0u) rec->tint_seen = (u8)rnd(120u);
    rec->flags = (u8)(NDS_FTR_LEAN_ROOT_COPY | (rnd(3u) ? NDS_FTR_LEAN_ROOT_LIT : 0u) | (rnd(9u) ? 0u : NDS_FTR_LEAN_ROOT_FENCE) | (rnd(8u) << 4));
    l->stats.texture_combine_count += rec->combine_count;
    l->m.run_count += rnd(9u); l->m.triangle_count += rnd(99u);
    { const u32 seen = (u32)p->tint_bind_seen + rec->tint_seen; p->tint_bind_seen = (u8)(seen > 255u ? 255u : seen); }
}

static void begin(List *l)
{
    memset(l, 0, sizeof(*l));
    l->p.words = l->words; l->p.root_count = ROOTS; l->p.root_rec_count = ROOTS;
    l->m.packet = &l->p; l->m.pk.words = l->words; l->m.pk.capacity = 6000u + rnd(2000u); l->m.pk.cmd_slot = 4u;
    ndsFtrLeanPack1(&l->m.pk, 0x32u, 0u); ndsFtrLeanPack1(&l->m.pk, 0x21u, 0u);
    if (rnd(3u) == 0u) (void)ndsFtrLeanPack(&l->m.pk, 0x15u, 0u);
    l->p.light_index = 2u; l->m.vtx10 = vtx10;
    l->stats.texture_combine_count = rnd(4u) ? 0u : rnd(200u);
    l->stats.light_dir_x = (s32)rnd(99u);
}

/* The two lists name their own words; everything else is compared as it is. */
static u32 same(List *a, List *b)
{
    List *const l[2] = { a, b }; u32 i, r;

    for (i = 0u; i < 2u; i++) {
        l[i]->p.words = NULL; l[i]->m.pk.words = NULL; l[i]->m.packet = NULL;
        /* (Without records their place is nobody's.) */
        if (l[i]->p.root_rec_count == 0u)
            memset(&l[i]->p.texgen_sites[l[i]->p.texgen_site_count], 0,
                   (NDS_FIGHTER_PACKET_TEXGEN_SITE_MAX - l[i]->p.texgen_site_count) * sizeof(l[i]->p.texgen_sites[0]));
    }
    r = memcmp(a, b, sizeof(List)) == 0;
    return r;
}
static void copy_of(List *l) { *l = base; l->p.words = l->m.pk.words = l->words; l->m.packet = &l->p; ndsFtrLeanPackClose(&l->m.pk); }

int main(void)
{
    static struct { NDSFtrLeanLook l; NDSFighterPacketTexture t[8]; } look;
    enum { COPIES, ROOTS_COPIED, DIFFER, FULL, MANY, SHIFTED, TINTED, REBASED, LOOKED, STORED, TILED, UNRECORDED, COUNTS };
    u32 c[COUNTS] = { 0 }, round, i, k;

    for (round = 0u; round < CASES; round++) {
        const u32 heavy = rnd(5u) == 0u, first = rnd(8u), at = first + ((rnd(4u) == 0u) ? rnd(3u) : 0u);
        const u32 n = rnd(3u) ? 1u + rnd(ROOTS - at) : 1u, kind = (n == 1u) ? rnd(8u) : 0u;
        NDSFtrLeanDonor donor = { &held.p, held.p.textures, 0u, kind & 1u, rnd(9u) };
        NDSFtrLeanSource *s = sNdsFtrLeanPlan.source;
        u32 copied, r;

        for (i = 0u; i < ROOTS; i++) {
            pres[i].flags = rnd(3u) ? 2u : 0u; pres[i].prim_color = rnd(4u); pres[i].light_dir_x = (s32)rnd(99u);
            inputs[i].preamble = rnd(9u) ? &pres[i] : NULL;
        }
        vtx10 = rnd(4u) != 0u;
        begin(&held); held.m.pk.capacity = 8192u;
        for (i = 0u; i < ROOTS; i++) block(&held, i, heavy);
        held.p.word_count = held.m.pk.count; held.p.tint_modulate = rnd(2u); held.p.tint_prim_hash = 5u;
        ndsFtrLeanRederiveSites(&held.p, 0u, held.p.site_count, inputs, held.p.tint_modulate);
        begin(&base); base.p.tint_modulate = held.p.tint_modulate ^ (rnd(3u) == 0u); base.p.tint_prim_hash = 5u + (rnd(5u) == 0u);
        for (i = 0u; i < first; i++) block(&base, i, heavy);
        base.m.light_written = rnd(2u);

        for (i = 0u; i < n; i++) {
            const NDSFtrLeanRootRec *rec = &ndsFtrLeanRootRecs(&held.p)[at + i];
            memset(&s[i], 0, sizeof(s[i])); s[i].rec = rec; s[i].key = rec->key;
            if (ndsFtrLeanBlockOfDonor(&donor, at + i, rec, &s[i].from) == FALSE) return 1;
        }
        if (kind & 2u) s->from.list = NULL;         /* a block of the store */
        if (kind & 4u) {
            look.l.texture_count = (u8)rnd(6u); s->look = &look.l; s->key ^= 0x5555u;
            for (i = 0u, k = 1u + rnd(9u); i < look.l.texture_count; i++, k += 1u + rnd(9u)) {
                look.t[i].slot_plus1 = (u16)k; look.t[i].name = (u16)(k * 5u); look.t[i].key_generation = k * 77u;
            }
        }
        copy_of(&by_run); copy_of(&by_root);
        copied = ndsFtrLeanBlocksCopy(&by_run.m, first, n, s, inputs, &by_run.stats);
        for (r = 0u; r < n && model(&by_root, first + r, &s[r]) != FALSE; r++) {}
        if (copied == FALSE) { c[DIFFER] += r == n; c[FULL]++; continue; }
        c[UNRECORDED] += by_run.p.root_rec_count == 0u;
        c[DIFFER] += r != n || same(&by_run, &by_root) == 0u;
        c[COPIES]++; c[ROOTS_COPIED] += n; c[MANY] += n > 1u; c[SHIFTED] += at != first; c[LOOKED] += (kind & 4u) != 0u;
        c[TINTED] += base.p.tint_modulate != held.p.tint_modulate; c[STORED] += (kind & 2u) != 0u; c[TILED] += kind & 1u;
        c[REBASED] += ((base.stats.texture_combine_count - s->rec->combine_base) & 63u) != 0u;
    }
    for (i = 0u; i < COUNTS; i++) printf("%u ", c[i]);
    return 0;
}
'''


def definition(source, name, opening='{', closing='}'):
    """The definition of a function or table, from its `static` to its closing brace."""
    at = re.search(rf'^static [^;{{]*?\b{name}\b(?=[^;]*\{{)', source, re.M | re.S).start()
    i = source.index(opening, at)
    depth = 0
    for i in range(i, len(source)):
        depth += (source[i] == opening) - (source[i] == closing)
        if depth == 0:
            return source[at:i + 1]
    raise AssertionError(name)


def struct(source, name):
    end = source.index(f'}} {name};') + len(f'}} {name};')
    return source[source.rindex('typedef struct', 0, end):end]


def program():
    lists = LISTS.read_text(encoding='utf-8')
    preamble = PREAMBLE.read_text(encoding='utf-8')
    macros = [re.search(rf'^#define {name} .*$', text, re.M).group() for text, names in (
        (preamble, ('NDS_FIGHTER_PACKET_INDEX_NONE', 'NDS_FIGHTER_PACKET_KEY_WORDS', 'NDS_FIGHTER_PACKET_SITE_MAX',
                    'NDS_FIGHTER_PACKET_TEXGEN_GROUP_MAX', 'NDS_FIGHTER_PACKET_TEXGEN_SITE_MAX',
                    'NDS_FIGHTER_PACKET_TEXTURE_MAX', 'NDS_FIGHTER_PACKET_TINT_BIND_MAX')),
        (lists, ('NDS_FTR_LEAN_ROOT_COPY', 'NDS_FTR_LEAN_ROOT_LIT', 'NDS_FTR_LEAN_ROOT_FENCE', 'NDS_FTR_LEAN_ROOT_RECS')))
        for name in names]
    parts = [HEAD] + macros
    parts += [struct(preamble, name) for name in (
        'NDSFighterPacketRoot', 'NDSFighterPacketShadeSite', 'NDSFighterPacketTexture', 'NDSFighterPacketTexgenGroup',
        'NDSFighterPacketTexgenSite', 'NDSFighterPacketTintBind', 'NDSFighterPacket')]
    parts += [struct(lists, name) for name in ('NDSFtrLeanPacker', 'NDSFtrLeanMat', 'NDSFtrLeanRootRec', 'NDSFtrLeanBlockSrc',
                                               'NDSFtrLeanDonor', 'NDSFtrLeanLook', 'NDSFtrLeanSource')]
    plan = lists[:lists.index('} sNdsFtrLeanPlan;') + len('} sNdsFtrLeanPlan;')]
    parts += [plan[plan.rindex('static struct'):],
              'static u32 ndsFtrLeanLookApply(u32 *w, u32 n, const NDSFtrLeanLook *l);']
    parts += [definition(lists, name) for name in ('ndsFtrLeanPack', 'ndsFtrLeanPackClose')]
    parts += [definition(lists, 'ndsFtrLeanPack1'), definition(lists, 'sNdsFtrLeanGxParams') + ';']
    parts += [definition(lists, name) for name in (
        'ndsFtrLeanRootRecs', 'ndsFtrLeanTexgenSiteRoom', 'ndsFtrLeanPackPad', 'ndsFtrLeanCopyWords', 'ndsFtrLeanRederiveSites',
        'ndsFtrLeanBlockOfDonor', 'ndsFtrLeanTintBindNow', 'ndsFtrLeanBlocksCopy')]
    return re.sub(r'__attribute__\(\((?:[^()]|\([^()]*\))*\)\)', '', '\n'.join(parts + [MAIN]))


def run(source, tmp_path, name='copy', cases=60000):
    c = tmp_path / f'{name}.c'
    c.write_text(source, encoding='utf-8')
    exe = tmp_path / f'{name}.exe'
    subprocess.run(['gcc', '-O2', '-w', f'-DCASES={cases}u', str(c), '-o', str(exe)], check=True)
    out = subprocess.run([str(exe)], capture_output=True, text=True, check=True).stdout
    return dict(zip('copies roots differ full many shifted tinted rebased looked stored tiled unrecorded'.split(), map(int, out.split())))


def test_blocks_are_copied_as_one_by_one(tmp_path):
    got = run(program(), tmp_path)
    assert got['differ'] == 0, got
    assert got['copies'] > 50000 and got['roots'] > 5 * got['copies'], got
    assert min(n for case, n in got.items() if case != 'differ') > 500, got


def test_a_mistake_is_noticed(tmp_path):
    source = program()
    for i, (right, wrong) in enumerate((
            ('to->root = (u8)root;\n        }\n        for (c = rec->tint_count', '}\n        for (c = rec->tint_count'),
            ('((rec->combine_base + ids)', '((rec->combine_base)'),
            ('to->origin_s += delta;', ''),
            ('(look != NULL) ? source->key : rec->key', 'rec->key'),
            ('(from->list->tint_modulate != packet->tint_modulate) ||', ''),
            ('tex_mask |= 1u << texture_at[b];', 'tex_mask |= 1u << b;'))):
        assert source.count(right) == 1, right
        assert run(source.replace(right, wrong), tmp_path, f'wrong{i}', 5000)['differ'] > 0, right
