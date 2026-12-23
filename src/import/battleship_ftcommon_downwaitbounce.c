#include <ef/effect.h>
#include <ft/fighter.h>
#include <sys/audio.h>

#define ftCommonDownWaitProcUpdate ndsBaseFTCommonDownWaitProcUpdate
#define ftCommonDownWaitProcInterrupt ndsBaseFTCommonDownWaitProcInterrupt
#define ftCommonDownWaitSetStatus ndsBaseFTCommonDownWaitSetStatus
#define ftCommonDownBounceProcUpdate ndsBaseFTCommonDownBounceProcUpdate
/* The definition (first token GObj) is the base; the call goes through the
 * port's, which has the hip posed first (nds_ft_pose.h). */
#define ftCommonDownBounceCheckUpOrDown(first) NDS_DOWN_BOUNCE_##first)
#define NDS_DOWN_BOUNCE_GObj ndsBaseFTCommonDownBounceCheckUpOrDown(GObj
#define NDS_DOWN_BOUNCE_fighter_gobj \
    (ftCommonDownBounceCheckUpOrDown)(fighter_gobj
#define ftCommonDownBounceUpdateEffects \
    ndsBaseFTCommonDownBounceUpdateEffects
#define ftCommonDownBounceSetStatus ndsBaseFTCommonDownBounceSetStatus

void ndsBaseFTCommonDownWaitProcUpdate(GObj *fighter_gobj);
void ndsBaseFTCommonDownWaitProcInterrupt(GObj *fighter_gobj);
void ndsBaseFTCommonDownWaitSetStatus(GObj *fighter_gobj);
void ndsBaseFTCommonDownBounceProcUpdate(GObj *fighter_gobj);
sb32 ndsBaseFTCommonDownBounceCheckUpOrDown(GObj *fighter_gobj);
void ndsBaseFTCommonDownBounceUpdateEffects(GObj *fighter_gobj);
void ndsBaseFTCommonDownBounceSetStatus(GObj *fighter_gobj);

#include "../../decomp/BattleShip-main/decomp/src/ft/ftcommon/ftcommondownwaitbounce.c"

#undef ftCommonDownWaitProcUpdate
#undef ftCommonDownWaitProcInterrupt
#undef ftCommonDownWaitSetStatus
#undef ftCommonDownBounceProcUpdate
#undef ftCommonDownBounceCheckUpOrDown
#undef NDS_DOWN_BOUNCE_GObj
#undef NDS_DOWN_BOUNCE_fighter_gobj
#undef ftCommonDownBounceUpdateEffects
#undef ftCommonDownBounceSetStatus
