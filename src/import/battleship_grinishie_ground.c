/* Bounded Mushroom Kingdom (Inishie) ground setup import, P2-4 stage 7.
 *
 * Mirrors the six stage wrappers beside it: this translation unit imports
 * decomp gr/grcommon/grinishie.c verbatim and exposes ndsGRInishieSetupInitAll
 * for the shared grCommonSetupInitAll gate. Only built when
 * NDS_STAGE_INISHIE=1.
 *
 * THIS IS THE MOST BESPOKE STAGE IN THE GAME BAR SECTOR Z, with three
 * independent systems rather than one hazard:
 *
 *   - The two seesaw platforms, which weigh the fighters standing on each
 *     line group (grinishie.c:90) and displace a moving yakumono.
 *   - The POW block, an ITEM spawned at a cached map-object position, whose
 *     damage reaches a fighter through ftMainCheckAddGroundHazard -- the
 *     ground-HAZARD seam this port gained with Planet Zebes.
 *   - The two Piranha Plants, also items, owned by the item system once
 *     spawned.
 *
 * The port already carried part of the first: battleship_grinishie_scale.c
 * imports grInishieMakeScale behind NDS_ENABLE_INISHIE_SOURCE_SCALE_SETUP.
 * That file stays as it is; this one brings in the whole stage, and the two
 * are mutually exclusive by flag rather than by luck -- see the Makefile.
 *
 * WHAT IS ABSENT AND WHY IT IS SAFE. Neither nITKindPowerBlock nor
 * nITKindPakkun has a maker yet, so both spawns return NULL. The source
 * guards on that in both places, and itPakkunCommonSetWaitFighter is
 * NULL-guarded at source too, so the seesaws run, the POW timer runs, and
 * neither item appears until its kind lands in P2-5.
 *
 * THE DEFENSIVE POW GUARD. grInishieMakePowerBlock (grinishie.c:515-522)
 * answers a POW map-object count of zero or above ten with
 * `while (TRUE) syDebugPrintf(...)`, exactly as Hyrule Castle does for its
 * tornado. Validate at grInishieMakeGround instead of entering that source
 * failure or refusing the whole common
 * stage setup: malformed POW data suppresses only the POW subsystem while the
 * scales and Piranha Plants still initialize.
 */
#if NDS_STAGE_INISHIE

#include <PR/gbi.h>
#include <PR/os.h>
#include <PR/ultratypes.h>
#include <ef/effect.h>
#include <ft/fighter.h>
#include <gm/gmsound.h>
#include <gr/ground.h>
#include <if/interface.h>
#include <it/item.h>
#include <mn/menu.h>
#include <nds/nds_renderer.h>
#include <nds/nds_startup.h>
#include <reloc_data.h>
#include <sc/scene.h>
#include <sys/obj.h>
#include <sys/objhelper.h>
#include <sys/objman.h>
#include <sys/rdp.h>
#include <sys/taskman.h>

/* Forward declarations mirroring the other stage wrappers. */
s32 syUtilsRandIntRange(s32 range);
void syDebugPrintf(const char *fmt, ...);
void scManagerRunPrintGObjStatus(void);

/* Offsets from decomp reloc_data.us.h:3920-3924, the authoritative symbol
 * table. */
#define NDS_RELOC_LVALUE(offset) (*(uintptr_t *)(uintptr_t)(offset))
/* THE MAP HEADER AS AN OFFSET, NOT AS A VARIABLE.
 *
 * The source subtracts `&ll<Stage>MapMapHeader` from gMPCollisionGroundData
 * to recover the file base, which works there because the symbol is a
 * link-time constant equal to its offset. Here it is a real uintptr_t in
 * .data, so `&` yields its RAM ADDRESS and the subtraction produces a wild
 * pointer -- and ndsRelocGetFileData hands an unrecognised file back
 * unchanged, so the wild pointer travels on rather than failing. Planet
 * Zebes aborted on exactly that: its acid handed a GRAttackColl of
 * 0x0019e214 to ftMainUpdateDamageStatGround, which loaded [r3, #4].
 *
 * Shadowing it with the offset restores the source's arithmetic. All nine
 * stage map files carry their header at 0x14 (reloc_data.us.h:3845-4030). */
#define llGRInishieMapMapHeader NDS_RELOC_LVALUE(0x14u)
#define llGRInishieMapScaleDObjDesc NDS_RELOC_LVALUE(0x380u)
#define llGRInishieMapMapHead NDS_RELOC_LVALUE(0x5f0u)
#define llGRInishieMapScaleRetractAnimJoint NDS_RELOC_LVALUE(0x734u)
#define llGRInishieMapPowerBlockGRAttackColl NDS_RELOC_LVALUE(0x0bcu)

void ndsBaseGRCommonSetupInitAll(void);

#define grInishieMakeGround ndsBaseGRInishieMakeGround
#include "../../decomp/BattleShip-main/decomp/src/gr/grcommon/grinishie.c"
#undef grInishieMakeGround

__attribute__((used)) volatile u32 gNdsGRInishiePowerBlockMapObjCount;
__attribute__((used)) volatile u32 gNdsGRInishiePowerBlockCountRefusedCount;

GObj *grInishieMakeGround(void)
{
    s32 pblock_count = mpCollisionGetMapObjCountKind(nMPMapObjKindPowerBlock);

    gNdsGRInishiePowerBlockMapObjCount = (u32)pblock_count;
    if ((pblock_count > 0) && (pblock_count <= 10))
    {
        return ndsBaseGRInishieMakeGround();
    }

    gNdsGRInishiePowerBlockCountRefusedCount++;
    grInishieInitHeaders();
    grInishieMakeScale();
    grInishieMakePakkun();
    return NULL;
}

/* Gameplay transcription notes (all numeric behaviour is the included source,
 * cited per constant -- nothing below re-states a number):
 *
 * - Seesaws: grInishieScaleUpdateWait (grinishie.c:118) alternates altitude
 *   and acceleration and falls past the source's own limit; Fall (:224),
 *   Step (:252) and Retract (:266) complete the cycle, dispatched by
 *   ScaleProcUpdate (:320) which also drives the yakumono position (:340-341).
 *   Pressure is the summed weight of every fighter whose floor line matches
 *   (:90).
 * - POW block: PBUpdateWait (:432) arms on battle start, PBSetWait (:442),
 *   PBUpdateMake (:449) spawns at a cached position, PBUpdateDamage (:477)
 *   clears the hazard after two tics, and CheckGetDamageKind (:545) yields
 *   nGMHitEnvironmentPowerBlock with the map's own GRAttackColl.
 * - Piranhas: PakkunSetWait (:402) and MakePakkun (:413), two of them at the
 *   PakkunL and PakkunR map objects.
 * - Bounds come from the source MPGroundData, not from any port constant.
 *
 * PRESENTATION ADAPTATIONS (gameplay untouched):
 * - The kingdom, its pipes and the background draw through the port's existing
 *   DObj renderer rather than an Inishie-specific native packet; the law 8
 *   packet for every stage is one pipeline job (P2-4n1).
 */
void ndsGRInishieSetupInitAll(void)
{
    ndsBaseGRCommonSetupInitAll();
}

/* INISHIE-SCALES: scale GObj accessors for the movement route. The source
 * keeps no GObj for the string tree or the two platforms: grInishieMakeScale
 * (grinishie.c:356-386) stores only their DObjs in
 * gGRCommonStruct.inishie.scale[]. Every DObj in a tree carries its owner's
 * GObj in parent_gobj (objman.c:1416,1439,1472), so the stored DObj recovers
 * the GObj. Pure accessors, no behaviour change; the movement route pairs
 * them with ground-kind/gkind/link checks. */
void *ndsGRInishiePakkunGObj(u32 index)
{
    return (index < 2u) ? (void *)gGRCommonStruct.inishie.pakkun_gobj[index] : NULL;
}

void *ndsGRInishieScaleStringGObj(u32 index)
{
    if ((index >= 2u) ||
        (gGRCommonStruct.inishie.scale[index].string_dobj == NULL))
    {
        return NULL;
    }
    return (void *)gGRCommonStruct.inishie.scale[index].string_dobj->parent_gobj;
}

void *ndsGRInishieScalePlatformGObj(u32 index)
{
    if ((index >= 2u) ||
        (gGRCommonStruct.inishie.scale[index].platform_dobj == NULL))
    {
        return NULL;
    }
    return (void *)gGRCommonStruct.inishie.scale[index].platform_dobj->parent_gobj;
}

#endif /* NDS_STAGE_INISHIE */
