#ifndef NDS_FT_POSE_LATE_H
#define NDS_FT_POSE_LATE_H

/* What of a clip may wait until its body is looked at (nds_ft_pose.h): with more
 * than this many bytes of it, no stream ends or loops within
 * NDS_FT_POSE_LATE_TICKS of the clip's start, so nothing outside the pose engine
 * -- the GObj's anim_frame, the last joint that runs -- can tell.
 * generate_battlepack_anim.py's late_rule reads both numbers here and refuses a
 * clip pack that breaks the rule; the packs' make rules name this file. */
#define NDS_FT_POSE_LATE_BYTES 1536u
#define NDS_FT_POSE_LATE_TICKS 3

#endif
