/* The hot half of src/nds/nds_ft_pose.c in ARM state in ITCM: the player of a
 * fighter's ~70 tracks and the key parser. Every fighter tick runs both. The
 * structs are include/nds/nds_ft_pose.h's (nds_ft_pose.c asserts the offsets
 * below) and the arithmetic is ndsAnimEvalQ's (nds_anim_fixed.h), whose C the
 * rare cases still call. */

	.syntax unified
	.arch armv5te
	.arm

	/* NdsFtPose */
	.equ POSE_TRACKS, 8
	.equ POSE_JOINTS, 12
	.equ POSE_DUE, 16
	.equ POSE_SCALES, 20
	.equ POSE_PHASE, 32
	.equ POSE_NOW, 36
	.equ POSE_NEXT_DUE, 40
	.equ POSE_FRAME_ENTRY, 48
	.equ POSE_COUNT, 57
	.equ POSE_PATHS, 63
	.equ POSE_BACKWARD, 64
	/* NdsFtPoseJoint */
	.equ JOINT_SIZE, 28
	.equ JOINT_DOBJ, 0
	.equ JOINT_SCRIPT, 4
	.equ JOINT_FRAME, 8
	.equ JOINT_BODY, 13
	.equ JOINT_SLOTS, 15
	/* NdsFtPoseTracks: five sets of 32 tracks, then an array a field */
	.equ SET_SIZE, 20
	.equ SET_OTHER, 4
	.equ SET_FIXED, 8
	.equ TRACKS_TRACK, 100
	.equ TRACKS_RATE, 2680
	.equ TRACKS_KIND, 3196
	.equ TRACKS_ID, 3325
	/* NdsFtPoseTrack */
	.equ TRACK_SIZE, 20
	.equ TRACK_DST, 4
	.equ TRACK_INVERT, 8
	.equ TRACK_VALUES, 12
	.equ TRACK_RATES, 16

	.equ KIND_LINEAR, 6
	.equ KIND_CUBIC, 7
	.equ KIND_FIXED, 0x80
	.equ TRAI, 3
	.equ DOBJ_TRANSLATE, 28
	.equ DOBJ_ROTATE, 48
	.equ DOBJ_SCALE, 64
	.equ DOBJ_FLAGS, 84
	.equ DOBJ_ANIM_JOINT, 112
	.equ DOBJ_ANIM_WAIT, 116
	.equ DOBJ_ANIM_FRAME, 124
	.equ DOBJ_PARTS, 132
	.equ PARTS_HAVE_ANIM, 14
	.equ ANIM_CHANGED, 0xfeffffff           /* AOBJ_ANIM_* */
	.equ ANIM_NULL, 0xff7fffff
	.equ STOPPED, 0x7fffffff

	/* nGCAnimEvent16*, as the key loop groups them */
	.equ OP_SETVALBLOCK, 2
	.equ OP_1611, 11
	.equ OP_TRAI, 12
	.equ OP_LOOP, 13
	.equ OP_SETFLAGS, 14
	.equ OPS_CUBIC, 0x1b0
	.equ OPS_LINEAR, 0x00c
	.equ OPS_RATE, 0x070
	.equ OPS_VALUE, 0x7bc
	.equ OPS_BLOCK, 0x4296

	.section .itcm.ft_pose,"ax",%progbits
	.align 2

/* void ndsFtPosePlay(NdsFtPose *pose, u32 which)
 *
 * `which` (nds_ft_pose.c): 0 the root's joints, 1 all, 2 the body's.
 *
 * Word by word: the moving rotations, the other values that can move, and the
 * values that cannot, which are stored again all the same: status code writes
 * joints between two plays (a leg on a slope, a spinning body), and the
 * source's player puts the animation's value back.
 *
 * r0 the word's tracks, r2 the set bits still to do. The tracks of one key
 * command share their phase and length, so the Hermite basis r5-r8 (h_vb h_vt
 * h_rb h_rt, Q16) stays from one track to the next: r3 and r4 are the word and
 * the reciprocal it was made for. */
	.equ FRAME_POSE, 0
	.equ FRAME_PHASE, 4
	.equ FRAME_BODY, 8
	.equ FRAME_SET, 12
	.equ FRAME_OTHER, 16
	.equ FRAME_FIXED, 20
	.equ FRAME_SLOT, 24
	.equ FRAME_BIT, 28
	.equ FRAME_SCALED, 32
	.equ FRAME_SHIFT, 36
	.equ FRAME_MOVES, 40
	.equ FRAME_SIZE, 44

	.global ndsFtPosePlay
	.type ndsFtPosePlay,%function
ndsFtPosePlay:
	push    {r4-r11, lr}
	sub     sp, sp, #FRAME_SIZE
	str     r0, [sp, #FRAME_POSE]
	mov     r4, r0
	mov     r5, r1
	ldrb    r2, [r0, #POSE_PATHS]
	cmp     r2, #0
	blne    ndsFtPosePlayPaths
	ldr     r0, [r4, #POSE_TRACKS]
	ldr     r1, [r4, #POSE_PHASE]
	ldr     r2, [r4, #POSE_SCALES]
	str     r1, [sp, #FRAME_PHASE]
	str     r5, [sp, #FRAME_BODY]
	str     r0, [sp, #FRAME_SET]
	str     r0, [sp, #FRAME_SLOT]
	cmp     r2, #0                          /* the shift of a scaled track */
	movne   r2, #10
	mvneq   r2, #0
	str     r2, [sp, #FRAME_SCALED]
	add     r0, r0, #TRACKS_TRACK
	mov     r4, #0x80000000                 /* no reciprocal: no basis */

.Lword:
	ldr     r9, [sp, #FRAME_SET]
	ldr     r1, [sp, #FRAME_BODY]
	ldmia   r9!, {r2, r10, r11, r12, lr}    /* turn other fixed path root */
	cmp     r1, #1
	andlo   r2, r2, lr
	andlo   r10, r10, lr
	andlo   r11, r11, lr
	bichi   r2, r2, lr
	bichi   r10, r10, lr
	bichi   r11, r11, lr
	str     r9, [sp, #FRAME_SET]
	str     r10, [sp, #FRAME_OTHER]
	str     r11, [sp, #FRAME_FIXED]
	cmp     r2, #0
	beq     .Lturns_done
.Lturn:
	clz     r1, r2
	mov     r12, #0x80000000
	bic     r2, r2, r12, lsr r1
	add     r1, r1, r1, lsl #2
	add     r1, r0, r1, lsl #2
	ldmia   r1, {r9, r10, r11, r12}         /* word dst invert values */
	cmp     r9, r3
	cmpeq   r11, r4
	blne    .Lbasis
	bmi     .Lturn_far
	/* As authored: a rotation's <<3 is in the last shift,
	 * ((8 * sum) + 2^15) >> 16 == (sum + 2^12) >> 13. No phase the basis takes
	 * can reach the Q12 clamp. */
	ldr     lr, [r1, #TRACK_RATES]
	mov     r1, r12, lsl #16
	mov     r1, r1, asr #16
	mov     r12, r12, asr #16
	smull   r9, r11, r1, r5
	smlal   r9, r11, r12, r6
	mov     r1, lr, lsl #16
	mov     r1, r1, asr #16
	mov     lr, lr, asr #16
	smlal   r9, r11, r1, r7
	smlal   r9, r11, lr, r8
	adds    r9, r9, #0x1000
	adc     r11, r11, #0
	mov     r9, r9, lsr #13
	orrs    r9, r9, r11, lsl #19
	beq     .Lturn_store
	/* Q12 to binary32: below 2^24 nothing rounds, and the leading bit lands on
	 * the exponent's last place, which counts it. */
	and     r11, r9, #0x80000000
	rsbmi   r9, r9, #0
	clz     r1, r9
	subs    r12, r1, #8
	bllo    .Lround
	mov     r9, r9, lsl r12
	rsb     r1, r1, #(157 - 12)
	add     r9, r9, r1, lsl #23
	orr     r9, r9, r11
.Lturn_store:
	str     r9, [r10]
	cmp     r2, #0
	bne     .Lturn
.Lturns_done:
	ldr     r2, [sp, #FRAME_OTHER]
	cmp     r2, #0
	bne     .Lother
.Lothers_done:
	ldr     r2, [sp, #FRAME_FIXED]
	cmp     r2, #0
	beq     .Lfixed_done
	mov     r12, #0x80000000
.Lfixed:
	clz     r1, r2
	bic     r2, r2, r12, lsr r1
	add     r1, r1, r1, lsl #2
	add     r1, r0, r1, lsl #2
	ldmia   r1, {r9, r10}
	cmp     r2, #0
	str     r9, [r10]
	bne     .Lfixed
.Lfixed_done:
	ldr     r1, [sp, #FRAME_SLOT]
	ldr     r2, [sp, #FRAME_POSE]
	add     r1, r1, #32
	str     r1, [sp, #FRAME_SLOT]
	ldr     r2, [r2, #POSE_TRACKS]
	add     r0, r0, #(32 * TRACK_SIZE)
	add     r2, r2, #128
	cmp     r1, r2
	blo     .Lword
	add     sp, sp, #FRAME_SIZE
	pop     {r4-r11, pc}

	/* Outside the basis's phases: the C evaluator. */
.Lturn_far:
	mov     r5, r0
	mov     r6, r2
	ldr     r0, [sp, #FRAME_POSE]
	add     r2, sp, #FRAME_MOVES
	bl      ndsFtPoseValue
	mov     r9, r0
	mov     r0, r5
	mov     r2, r6
	b       .Lturn_store

	/* r9 a magnitude of 2^24 or more, r1 its leading zeros: its significand to
	 * nearest, ties to even, and the caller's shift 0. */
.Lround:
	mov     r9, r9, lsl r1
	mov     r12, r9, lsr #8
	and     r9, r9, #0xff
	cmp     r9, #0x80
	tsteq   r12, #1
	addhi   r12, r12, #1
	mov     r9, r12
	mov     r12, #0
	bx      lr

	/* The Hermite basis of ndsAnimEvalQ for a track's word r9 and reciprocal
	 * r11: N clear, or N set with a phase outside [0, 1024] frames. Keeps r0,
	 * r1, r2, r10 and r12. */
.Lbasis:
	ldr     r5, [sp, #FRAME_PHASE]
	mov     r3, r9
	mov     r4, r11
	add     r9, r9, r5
	cmp     r9, #0x400000
	bhi     .Lbasis_none
	mov     r5, #0x2000000
	mov     r6, #0
	smlal   r5, r6, r9, r11
	mov     r5, r5, lsr #26
	orr     r5, r5, r6, lsl #6              /* t = phase * invert */
	cmp     r5, #0x20000
	movhi   r5, #0x20000
	mov     r6, #0x8000
	mov     r7, #0
	umlal   r6, r7, r5, r5
	mov     r6, r6, lsr #16
	orr     r6, r6, r7, lsl #16             /* t^2 */
	mov     r7, #0x8000
	mov     r8, #0
	umlal   r7, r8, r6, r5
	mov     r7, r7, lsr #16
	orr     r7, r7, r8, lsl #16             /* t^3 */
	sub     r8, r6, r5                      /* t^2 - t */
	add     r6, r6, r6, lsl #1
	sub     r6, r6, r7, lsl #1              /* h_vt = 3t^2 - 2t^3 */
	sub     r7, r8, r5
	add     r7, r7, #0x10000                /* t^2 - 2t + 1 */
	mov     r5, #0x800
	mov     r11, #0
	smlal   r5, r11, r9, r7
	mov     r7, r5, lsr #12
	orr     r7, r7, r11, lsl #20            /* h_rb */
	mov     r5, #0x800
	mov     r11, #0
	smlal   r5, r11, r9, r8
	mov     r8, r5, lsr #12
	orr     r8, r8, r11, lsl #20            /* h_rt */
	rsb     r5, r6, #0x10000                /* h_vb = 1 - h_vt */
	cmp     r0, #0
	bx      lr
.Lbasis_none:
	movs    r4, #0x80000000
	bx      lr

	/* Steps, Linears, translate and scale Cubics, and each key's first
	 * evaluation of a value that will not move again: it leaves for the fixed
	 * set with its bits in `word` and its phase in the rates, both zero. */
.Lother:
	ldr     r9, [sp, #FRAME_SLOT]
	clz     r1, r2
	mov     r12, #0x80000000
	mov     r12, r12, lsr r1
	bic     r2, r2, r12
	str     r12, [sp, #FRAME_BIT]
	add     r9, r9, r1
	add     lr, r1, r1, lsl #2
	ldrb    r3, [r9, #TRACKS_KIND]
	ldrb    r4, [r9, #TRACKS_ID]
	add     r1, r0, lr, lsl #2
	mov     r5, #3                          /* the value's shift into Q12 */
	cmp     r4, #TRAI
	movhs   r5, #10
	cmp     r4, #7
	movhs   r5, #0
	ldr     r12, [sp, #FRAME_SCALED]
	str     r5, [sp, #FRAME_SHIFT]
	cmp     r5, r12
	beq     .Lother_far
	ldmia   r1, {r8, r10, r11, r12, lr}     /* word dst invert values rates */
	ldr     r7, [sp, #FRAME_PHASE]
	cmp     r3, #KIND_LINEAR
	add     r8, r8, r7
	bhi     .Lcubic
	beq     .Llinear
	cmp     r11, r8                         /* Step: taken at its frame count */
	movgt   r12, r12, lsl #16
	movgt   r11, #1
	movle   r11, lr, asr #16
	/* r12 the value in the top half, r11 zero when it stays */
.Lwhole_value:
	mov     r12, r12, asr #16
	mov     r9, r12, lsl r5
.Lother_value:
	cmp     r9, #0
	beq     .Lother_store
	and     r8, r9, #0x80000000
	rsbmi   r9, r9, #0
	clz     lr, r9
	mov     r7, r1
	mov     r1, lr
	subs    r12, r1, #8
	bllo    .Lround
	mov     r9, r9, lsl r12
	rsb     r1, r1, #(157 - 12)
	add     r9, r9, r1, lsl #23
	orr     r9, r9, r8
	mov     r1, r7
.Lother_store:
	str     r9, [r10]
	ldr     r12, [sp, #FRAME_POSE]
	ldrb    r12, [r12, #POSE_BACKWARD]
	orrs    r11, r11, r12
	bne     .Lother_next
	ldr     r12, [r1]
	str     r9, [r1]
	str     r12, [r1, #TRACK_RATES]
	ldr     r8, [sp, #FRAME_BIT]
	ldr     r9, [sp, #FRAME_SET]            /* the next word's */
	ldr     r10, [r9, #(SET_OTHER - SET_SIZE)]
	ldr     r12, [r9, #(SET_FIXED - SET_SIZE)]
	eor     r10, r10, r8
	orr     r12, r12, r8
	str     r10, [r9, #(SET_OTHER - SET_SIZE)]
	str     r12, [r9, #(SET_FIXED - SET_SIZE)]
	clz     r8, r8
	ldr     r9, [sp, #FRAME_SLOT]
	add     r9, r9, r8
	ldrb    r12, [r9, #TRACKS_KIND]
	orr     r12, r12, #KIND_FIXED
	strb    r12, [r9, #TRACKS_KIND]
.Lother_next:
	cmp     r2, #0
	bne     .Lother
	mov     r4, #0x80000000
	b       .Lothers_done

.Lother_far:
	mov     r5, r0
	mov     r6, r2
	mov     r7, r1
	ldr     r0, [sp, #FRAME_POSE]
	add     r2, sp, #FRAME_MOVES
	bl      ndsFtPoseValue
	mov     r9, r0
	mov     r0, r5
	mov     r2, r6
	mov     r1, r7
	ldr     r10, [r1, #TRACK_DST]
	ldr     r11, [sp, #FRAME_MOVES]
	b       .Lother_store

	/* q = base + ((phase * rate + 2^15) >> 16) */
.Llinear:
	ldr     r9, [sp, #FRAME_SLOT]
	ldr     r4, [sp, #FRAME_BIT]
	clz     r4, r4
	ldr     r3, [sp, #FRAME_POSE]
	ldr     r3, [r3, #POSE_TRACKS]
	sub     r9, r9, r3
	add     r9, r9, r4
	add     r3, r3, r9, lsl #2
	ldr     r3, [r3, #TRACKS_RATE]
	mov     r12, r12, lsl #16
	cmp     r3, #0
	moveq   r11, lr, asr #16
	beq     .Lwhole_value
	mov     r4, #0x8000
	mov     r6, #0
	smlal   r4, r6, r8, r3
	mov     r9, r4, lsr #16
	orr     r9, r9, r6, lsl #16
	mov     r6, r6, asr #16
	cmp     r6, r9, asr #31
	bne     .Lother_far
	mov     r12, r12, asr #16
	mov     r12, r12, lsl r5
	adds    r9, r9, r12
	bvs     .Lother_far
	mov     r11, #1
	b       .Lother_value

.Lcubic:
	/* Equal ends and no rates: h_vb + h_vt is exactly 1. */
	cmp     r12, r12, ror #16
	cmpeq   lr, #0
	moveq   r11, #0
	beq     .Lwhole_value
	ldr     r9, [r1]
	bl      .Lbasis
	bmi     .Lother_far
	ldr     r4, [sp, #FRAME_SHIFT]
	ldr     lr, [r1, #TRACK_RATES]
	mov     r3, r12, lsl #16
	mov     r3, r3, asr #16
	mov     r12, r12, asr #16
	cmp     r4, #10                         /* translate: 8 rate units a value's */
	moveq   r3, r3, lsl #3
	moveq   r12, r12, lsl #3
	smull   r9, r11, r3, r5
	smlal   r9, r11, r12, r6
	mov     r3, lr, lsl #16
	mov     r3, r3, asr #16
	mov     lr, lr, asr #16
	smlal   r9, r11, r3, r7
	smlal   r9, r11, lr, r8
	moveq   r4, #(16 - 7)
	movne   r4, #16
	mov     r3, #1
	mov     r3, r3, lsl r4
	adds    r9, r9, r3, lsr #1
	adc     r11, r11, #0
	mov     r9, r9, lsr r4
	rsb     r3, r4, #32
	orr     r9, r9, r11, lsl r3
	mov     r11, r11, asr r4
	cmp     r11, r9, asr #31
	bne     .Lother_far
	mov     r11, #1
	b       .Lother_value
	.size ndsFtPosePlay, .-ndsFtPosePlay

/* const AObjEvent16 *ndsFtPoseKeys(NdsFtPose *pose, u32 e,
 *     const AObjEvent16 *pc, u32 command, u32 payload, s32 rel)
 *
 * One key command's tracks (ftanim.c:131-338, its six textually like cases);
 * returns the cursor past its arguments. `rel` is `-anim_wait`, the phase a new
 * segment has on this tick, less the pose's phase: the source's
 * `-anim_wait - anim_speed` and the speed its player adds. The set a track goes
 * to decides who evaluates it; a value that turns out not to move is found by
 * its first evaluation, after every command of the tick.
 *
 * r4 the tracks, r5 the joint, r6 the cursor, r7 the tracks to do, r8 the
 * command's bit, r9 the payload, r10 the length word it stands for, r11 rel. A
 * track: r0 its id, r1 its slot, r2 itself, lr its rates. */
	.global ndsFtPoseKeys
	.type ndsFtPoseKeys,%function
ndsFtPoseKeys:
	push    {r4-r11, lr}
	ldr     r9, [sp, #36]
	ldr     r11, [sp, #40]
	push    {r0-r2}
	ldr     r4, [r0, #POSE_TRACKS]
	ldr     r5, [r0, #POSE_JOINTS]
	rsb     r1, r1, r1, lsl #3
	add     r5, r5, r1, lsl #2
	mov     r6, r2
	mov     r7, r3, lsl #17
	mov     r7, r7, lsr #22
	and     r3, r3, #31
	mov     r8, #1
	mov     r8, r8, lsl r3
	mov     r10, r9, lsl #12                /* frames: Step's and 1611's */
	tst     r8, #OPS_CUBIC
	cmpne   r9, #0
	beq     .Lkey_next
	ldr     r0, .Lreciprocals
	cmp     r9, #256
	movhs   r10, #0
	ldrlo   r10, [r0, r9, lsl #2]
	cmp     r10, #0
	bne     .Lkey_next
	mov     r0, r9
	bl      ndsFtPoseRecipSlow
	mov     r10, r0
.Lkey_next:
	cmp     r7, #0
	beq     .Lkeys_done
.Lkey:
	rsb     r0, r7, #0
	and     r0, r0, r7
	eor     r7, r7, r0
	clz     r0, r0
	rsb     r0, r0, #31
	add     r1, r5, r0
	ldrb    r1, [r1, #JOINT_SLOTS]
	cmp     r1, #0xff
	beq     .Lkey_new
.Lkey_track:
	add     r2, r1, r1, lsl #2
	add     r2, r4, r2, lsl #2
	add     r2, r2, #TRACKS_TRACK
	add     r3, r4, r1
	ldrb    r12, [r3, #TRACKS_KIND]
	ldr     lr, [r2, #TRACK_RATES]
	tst     r12, #KIND_FIXED                /* its phase and zero rates back */
	strne   lr, [r2]
	movne   lr, #0
	bicne   r12, r12, #KIND_FIXED
	tst     r8, #((1 << 6) | (1 << OP_1611))
	bne     .Lkey_no_value
	ldrh    r3, [r6], #2
	cmp     r0, #TRAI
	beq     .Lkey_trai
.Lkey_target:
	cmp     r12, #1                         /* no kind yet, and a payload */
	rsbslo  r12, r9, #0
	blo     .Lkey_first
.Lkey_base:
	ldrh    r12, [r2, #(TRACK_VALUES + 2)]
	str     r11, [r2]
	orr     r12, r12, r3, lsl #16           /* the old target is the base */
	str     r12, [r2, #TRACK_VALUES]
	tst     r8, #OPS_CUBIC
	beq     .Lkey_line
	cmp     r9, #0
	strne   r10, [r2, #TRACK_INVERT]
	mov     lr, lr, lsr #16                 /* so is the old target rate */
	mov     r3, #KIND_CUBIC
	tst     r8, #OPS_RATE
	bne     .Lkey_rate
.Lkey_store:
	/* r3 the kind, r12 the values */
	str     lr, [r2, #TRACK_RATES]
	mov     r2, #SET_OTHER
	cmp     r0, #TRAI
	moveq   r2, #12
	bhs     .Lkey_set
	cmp     r3, #KIND_CUBIC
	bne     .Lkey_set
	teq     r12, r12, ror #16
	teqeq   lr, #0
	movne   r2, #0                          /* a rotation that moves */
.Lkey_set:
	add     r12, r4, r1
	strb    r3, [r12, #TRACKS_KIND]
	and     r3, r1, #31
	mov     r1, r1, lsr #5
	add     r1, r1, r1, lsl #2
	add     r1, r4, r1, lsl #2
	mov     lr, #0x80000000
	mov     lr, lr, lsr r3
	ldr     r0, [r1, r2]
	tst     r0, lr
	bne     .Lkey_placed                    /* there, so in no other */
	ldmia   r1, {r0, r3, r12}
	bic     r0, r0, lr
	bic     r3, r3, lr
	bic     r12, r12, lr
	stmia   r1, {r0, r3, r12}
	ldr     r0, [r1, r2]
	orr     r0, r0, lr
	str     r0, [r1, r2]
.Lkey_placed:
	cmp     r7, #0
	bne     .Lkey
.Lkeys_done:
	mov     r0, r6
	add     sp, sp, #12
	pop     {r4-r11, pc}

.Lkey_line:
	mov     lr, #0
	tst     r8, #OPS_LINEAR
	moveq   r3, #5
	streq   r10, [r2, #TRACK_INVERT]
	beq     .Lkey_store
	mov     r3, #KIND_LINEAR
	cmp     r9, #1
	blo     .Lkey_store
	bhi     .Lkey_divide
	/* A key a frame, as the contents' clips have: the rate is the step,
	 * Q16, by the track's class (ndsFtPoseLinearRate). */
	mov     lr, r12, lsl #16
	mov     r3, r12, asr #16
	sub     r3, r3, lr, asr #16
	cmp     r0, #TRAI
	movlo   r3, r3, lsl #7
	blo     .Lkey_line_rate
	sub     lr, r0, #4
	cmp     lr, #3
	movlo   r3, r3, lsl #14
	movhs   r3, r3, lsl #4
.Lkey_line_rate:
	add     lr, r4, r1, lsl #2
	str     r3, [lr, #TRACKS_RATE]
	mov     lr, #0
	mov     r3, #KIND_LINEAR
	b       .Lkey_store
.Lkey_divide:
	push    {r0-r2, r12}
	mov     r3, r0
	mov     r0, r12, lsl #16
	mov     r0, r0, asr #16
	mov     r1, r12, asr #16
	mov     r2, r9
	bl      ndsFtPoseLinearRate
	mov     r3, r0
	pop     {r0-r2, r12}
	b       .Lkey_line_rate

	/* SetTargetRate and Event1611: the kind and the values stay. */
.Lkey_no_value:
	tst     r8, #(1 << 6)
	ldreq   r3, [r2]
	addeq   r3, r3, r10
	streq   r3, [r2]
	beq     .Lkey_kept
	mov     lr, lr, lsl #16
	mov     lr, lr, lsr #16
.Lkey_rate:
	ldrh    r3, [r6], #2
	cmp     r0, #7
	bhs     .Lkey_rate_scaled
	cmp     r0, #TRAI
	beq     .Lkey_rate_scaled
.Lkey_rate_target:
	orr     lr, lr, r3, lsl #16
	tst     r8, #(1 << 6)
	moveq   r3, #KIND_CUBIC
	beq     .Lkey_store
.Lkey_kept:
	add     r3, r4, r1
	ldrb    r3, [r3, #TRACKS_KIND]
	ldr     r12, [r2, #TRACK_VALUES]
	bics    r3, r3, #KIND_FIXED
	bne     .Lkey_store
	str     lr, [r2, #TRACK_RATES]          /* no kind yet: nothing plays it */
	b       .Lkey_next

	/* The rare arms, all through C. */
.Lkey_rate_scaled:
	push    {r0-r3, r12, lr}
	add     r1, r0, #1
	mov     r2, #1
	b       .Lkey_scaled
.Lkey_trai:
	push    {r0-r3, r12, lr}
	mov     r1, #(TRAI + 1)
	mov     r2, #0
.Lkey_scaled:
	mov     r0, r3, lsl #16
	mov     r0, r0, asr #16
	mov     r5, r2
	bl      ndsFtAnimTargetQ
	str     r0, [sp, #12]
	cmp     r5, #0
	ldr     r5, [sp, #(24 + 0)]             /* the pose */
	ldr     r0, [sp, #(24 + 4)]             /* the entry */
	ldr     r5, [r5, #POSE_JOINTS]
	rsb     r0, r0, r0, lsl #3
	add     r5, r5, r0, lsl #2
	pop     {r0-r3, r12, lr}
	bne     .Lkey_rate_target
	b       .Lkey_target
.Lkey_first:
	push    {r0-r3, r12, lr}
	mov     r2, r0
	mov     r1, r5
	ldr     r0, [sp, #24]                   /* the pose */
	bl      ndsFtPoseSeedBase
	ldr     r2, [sp, #8]
	strh    r0, [r2, #(TRACK_VALUES + 2)]
	pop     {r0-r3, r12, lr}
	b       .Lkey_base
.Lkey_new:
	str     r0, [sp, #8]
	mov     r2, r0
	ldmia   sp, {r0, r1}
	bl      ndsFtPoseNewTrack
	mov     r1, r0
	ldr     r0, [sp, #8]
	b       .Lkey_track
.Lreciprocals:
	.word   gNdsFtPoseRecipQ30
	.size ndsFtPoseKeys, .-ndsFtPoseKeys

/* void ndsFtPoseParseWhole(NdsFtPose *pose, u32 e, s32 wait)
 *
 * Entry `e`'s commands on the whole clock, from an anim_wait that has run out
 * until it is positive again or the clip ends.
 *
 * r4 the pose, r5 the entry, r6 the wait, r7 the joint, r8 the cursor, r9 the
 * commands it may still take, r10 the command, r11 its payload. */
	/* Main RAM: 9 to 49 calls a frame with four fighters, but cheap there by
	 * the cache simulation (linker/nds_hot_text.ld, the thirteenth pack). */
	.section .text.ndsFtPoseParseWhole,"ax",%progbits
	.align 2
	.global ndsFtPoseParseWhole
	.type ndsFtPoseParseWhole,%function
ndsFtPoseParseWhole:
	push    {r2, r3, r4-r11, r12, lr}
	mov     r4, r0
	mov     r5, r1
	mov     r6, r2
	ldr     r7, [r0, #POSE_JOINTS]
	rsb     r1, r1, r1, lsl #3
	add     r7, r7, r1, lsl #2
	ldr     r8, [r7, #JOINT_SCRIPT]
	mov     r9, #4096
.Lcommand:
	movs    r10, r8
	ldrhne  r10, [r8]
	ands    r3, r10, #31
	beq     .Lclip_end
	cmp     r3, #OP_SETFLAGS
	bhi     .Lrunaway
	subs    r9, r9, #1
	beq     .Lrunaway
	add     r8, r8, #2
	cmp     r3, #OP_LOOP
	beq     .Lclip_loop
	cmp     r3, #OP_TRAI
	beq     .Lclip_path
	tst     r10, #0x8000
	ldrhne  r11, [r8], #2
	moveq   r11, #0
	cmp     r3, #OP_SETFLAGS
	bne     .Lnot_flags
	ldr     r0, [r7, #JOINT_DOBJ]
	mov     r1, r10, lsr #5
	strb    r1, [r0, #DOBJ_FLAGS]
	b       .Lblock
.Lnot_flags:
	cmp     r3, #OP_SETVALBLOCK
	blo     .Lblock
	ldr     r1, [r4, #POSE_PHASE]
	add     r1, r1, r6, lsl #12
	rsb     r12, r1, #0
	str     r11, [sp]
	str     r12, [sp, #4]
	mov     r0, r4
	mov     r1, r5
	mov     r2, r8
	mov     r3, r10
	bl      ndsFtPoseKeys
	mov     r8, r0
.Lblock:
	and     r3, r10, #31
	mov     r1, #(OPS_BLOCK & 0xff00)
	orr     r1, r1, #(OPS_BLOCK & 0xff)
	mov     r1, r1, lsr r3
	tst     r1, #1
	addne   r6, r6, r11
.Lcommand_done:
	cmp     r6, #0
	ble     .Lcommand
	str     r8, [r7, #JOINT_SCRIPT]
	ldr     r0, [r4, #POSE_NOW]
	ldr     r1, [r4, #POSE_DUE]
	add     r0, r0, r6
	str     r0, [r1, r5, lsl #2]
.Lparsed:
	pop     {r2, r3, r4-r11, r12, pc}

	/* `func_anim` has no writer anywhere in decomp/src or src/ (only `= NULL`),
	 * so the source's `is_anim_root` callback is dead. */
.Lclip_loop:
	ldrsh   r0, [r8]
	add     r0, r0, r0, lsr #31             /* s / 2, toward zero */
	mov     r0, r0, asr #1
	add     r8, r8, r0, lsl #1
	ldr     r0, [r4, #POSE_NOW]
	add     r0, r0, r6
	rsb     r0, r0, #0                      /* anim_frame = -anim_wait */
	str     r0, [r7, #JOINT_FRAME]
	str     r5, [r4, #POSE_FRAME_ENTRY]
	b       .Lcommand_done

.Lclip_path:
	ldrb    r0, [r7, #(JOINT_SLOTS + TRAI)]
	cmp     r0, #0xff
	bne     1f
	mov     r0, r4
	mov     r1, r5
	mov     r2, #TRAI
	bl      ndsFtPoseNewTrack
1:	ldrsh   r1, [r8]
	add     r1, r1, r1, lsr #31
	mov     r1, r1, asr #1
	add     r1, r8, r1, lsl #1
	add     r8, r8, #2
	ldr     r2, [r4, #POSE_TRACKS]
	add     r0, r0, r0, lsl #2
	add     r2, r2, r0, lsl #2
	str     r1, [r2, #(TRACKS_TRACK + TRACK_DST)]
	mov     r0, #1
	strb    r0, [r4, #POSE_PATHS]
	b       .Lcommand_done

.Lclip_end:
	ldr     r0, [r4, #POSE_NOW]
	sub     r0, r6, r0
	str     r0, [r7, #JOINT_FRAME]          /* anim_frame = anim_wait */
	mov     r0, r4
	mov     r1, r5
	mov     r2, r8
	mov     r3, r6, lsl #12
	bl      ndsFtPoseEnd
	b       .Lparsed
.Lrunaway:
	mov     r0, r4
	mov     r1, r5
	mov     r2, r8
	bl      ndsFtPoseRunaway
	b       .Lparsed
	.size ndsFtPoseParseWhole, .-ndsFtPoseParseWhole

/* void ndsFtPoseTakeJoints(NdsFtPose *pose, const u32 *at, u32 which)
 *
 * A start image's joints (scripts/generate_battlepack_anim.py), those that
 * `which` names as ndsFtPosePlay's does: their cursors, waits and tracks, and
 * each track's value now into its joint. The others' places stay free. A track's
 * number is its place in the image; its value the target of one that is fixed,
 * the base of one that moves.
 *
 * r0 the image, r2 the DObj, r4 a track's byte in `kind` and with it the
 * track's number, r5 its words, r11 the joint's slots. A group: r1 its word, the
 * tracks to do on top and the kind below; r8 the length, r6 or r10 the phase. */
	.equ TAKE_PLACES, 0                     @ an id's place in the DObj << 8
	.equ TAKE_WHICH, 40                     @ | its exponent less its zeros
	.equ TAKE_DUE, 44
	.equ TAKE_JOINT, 48
	.equ TAKE_JOINTS_END, 52
	.equ TAKE_PHASE, 56
	.equ TAKE_NEXT, 60
	.equ TAKE_RECIPROCALS, 64
	.equ TAKE_END, 68
	.equ TAKE_SIZE, 72
	.equ IMAGE_RECIPROCAL, 1 << 3
	.equ IMAGE_FIXED, 1 << 7
	.equ IMAGE_ALT, 1 << 13

	.section .text.ndsFtPoseTakeJoints,"ax",%progbits
	.align 2
	.global ndsFtPoseTakeJoints
	.type ndsFtPoseTakeJoints,%function
ndsFtPoseTakeJoints:
	push    {r0, r4-r11, lr}
	sub     sp, sp, #TAKE_SIZE
	adr     r3, .Ltake_places
	ldmia   r3, {r4-r12, lr}
	stmia   sp, {r4-r12, lr}
	ldr     r4, [r0, #POSE_TRACKS]
	ldr     r6, [r0, #POSE_DUE]
	ldr     r7, [r0, #POSE_JOINTS]
	ldrb    r8, [r0, #POSE_COUNT]
	ldr     r9, [r0, #POSE_PHASE]
	ldr     r11, .Ltake_reciprocals
	rsb     r8, r8, r8, lsl #3
	add     r8, r7, r8, lsl #2
	rsb     r9, r9, #0
	mvn     r10, #0x80000000
	add     r12, sp, #TAKE_WHICH
	stmia   r12, {r2, r6-r11}
	mov     r0, r1
	add     r5, r4, #TRACKS_TRACK
.Ltake_joint:
	add     r12, sp, #TAKE_DUE
	ldmia   r12, {r7, r11, r12}
	cmp     r11, r12
	beq     .Ltake_done
	ldmia   r11, {r2, r3}                   @ its DObj and its cursor
	add     r8, r7, #4
	add     r9, r11, #JOINT_SIZE
	str     r8, [sp, #TAKE_DUE]
	str     r9, [sp, #TAKE_JOINT]
	cmp     r3, #0
	beq     .Ltake_joint
	ldr     r1, [r0], #4
	ldrb    r6, [r11, #JOINT_BODY]
	ldr     r8, [sp, #TAKE_WHICH]
	and     r9, r1, #0x3f00
	add     r9, r0, r9, lsr #6
	cmp     r8, #1
	cmpne   r6, r8, lsr #1
	bne     .Ltake_other
	and     r8, r1, #0x3f8000
	add     r3, r3, r8, lsr #14
	mov     r8, #0
	stmib   r11, {r3, r8}                   @ behind the commands, at frame 0
	mov     r8, #0x3f800000
	str     r8, [r2, #DOBJ_ANIM_WAIT]
	ldr     r12, [sp, #TAKE_NEXT]
	mov     r8, r1, lsr #22
	str     r8, [r7]
	cmp     r8, r12
	strlt   r8, [sp, #TAKE_NEXT]
	add     r11, r11, #JOINT_SLOTS
	str     r9, [sp, #TAKE_END]
	cmp     r0, r9
	beq     .Ltake_joint
.Ltake_group:
	ldr     r1, [r0], #4
	ldr     r10, [sp, #TAKE_PHASE]
	and     r3, r1, #(255 << 14)            @ frames
	and     r12, r1, #(31 << 8)             @ of them played
	tst     r1, #IMAGE_RECIPROCAL
	moveq   r8, r3, lsr #2
	ldrne   r8, [sp, #TAKE_RECIPROCALS]
	ldrne   r8, [r8, r3, lsr #12]
	add     r10, r10, r12, lsl #4
	bic     r1, r1, #IMAGE_RECIPROCAL
	tst     r1, #IMAGE_FIXED
	bne     .Ltake_fixed
	mov     r6, r10
.Ltake_move:
	clz     r3, r1
	mov     lr, #0x80000000
	bic     r1, r1, lr, lsr r3
	ldr     r12, [sp, r3, lsl #2]
	ldmia   r0!, {r9, r10}                  @ values, rates
	strb    r1, [r4, #TRACKS_KIND]
	strb    r3, [r4, #TRACKS_ID]
	strb    r4, [r11, r3]
	add     r7, r2, r12, lsr #8
	tst     r1, #IMAGE_ALT
	bne     .Ltake_line
.Ltake_words:
	stmia   r5!, {r6-r10}
	movs    r9, r9, lsl #16
	and     lr, lr, r9
	rsbmi   r9, r9, #0
	clzne   r3, r9
	movne   r9, r9, lsl r3
	addne   lr, lr, r9, lsr #8
	rsbne   r3, r3, r12
	addne   lr, lr, r3, lsl #23             @ the place is even: it falls out
	str     lr, [r7]
	add     r4, r4, #1
	cmp     r1, #(1 << 22)
	bhs     .Ltake_move
.Ltake_group_done:
	ldr     r9, [sp, #TAKE_END]
	cmp     r0, r9
	bne     .Ltake_group
	b       .Ltake_joint

.Ltake_fixed:
	clz     r3, r1
	mov     lr, #0x80000000
	bic     r1, r1, lr, lsr r3
	ldr     r12, [sp, r3, lsl #2]
	ldrh    r9, [r0], #2
	strb    r1, [r4, #TRACKS_KIND]
	strb    r3, [r4, #TRACKS_ID]
	strb    r4, [r11, r3]
	add     r7, r2, r12, lsr #8
	mov     r6, r9, lsl #16
	tst     r1, #IMAGE_ALT
	orreq   r9, r9, r6
	movne   r9, r6
	movs    r3, r6
	and     r6, r6, lr
	rsbmi   r3, r3, #0
	clzne   lr, r3
	movne   r3, r3, lsl lr
	addne   r6, r6, r3, lsr #8
	rsbne   lr, lr, r12
	addne   r6, r6, lr, lsl #23
	stmia   r5!, {r6-r10}
	str     r6, [r7]
	add     r4, r4, #1
	cmp     r1, #(1 << 22)
	bhs     .Ltake_fixed
	add     r0, r0, #2                      @ to a whole word
	bic     r0, r0, #3
	b       .Ltake_group_done

	/* A Linear track's rate, in its own array. */
.Ltake_line:
	bic     lr, r4, #0xff
	and     r3, r4, #0xff
	add     lr, lr, r3, lsl #2
	str     r10, [lr, #TRACKS_RATE]
	mov     lr, #0x80000000
	mov     r10, #0
	b       .Ltake_words

.Ltake_other:
	and     r1, r1, #15
	add     r4, r4, r1
	add     r1, r1, r1, lsl #2
	add     r5, r5, r1, lsl #2
	mov     r0, r9
	b       .Ltake_joint
.Ltake_done:
	ldr     r1, [sp, #TAKE_NEXT]
	add     sp, sp, #TAKE_SIZE
	pop     {r0, r4-r11, lr}
	str     r1, [r0, #POSE_NEXT_DUE]
	bx      lr
.Ltake_places:
	.irp    place, DOBJ_ROTATE, DOBJ_ROTATE + 4, DOBJ_ROTATE + 8
	.word   ((\place) << 8) | (127 + 31 - 16 - 9 - 1)
	.endr
	.word   0
	.irp    place, DOBJ_TRANSLATE, DOBJ_TRANSLATE + 4, DOBJ_TRANSLATE + 8
	.word   ((\place) << 8) | (127 + 31 - 16 - 2 - 1)
	.endr
	.irp    place, DOBJ_SCALE, DOBJ_SCALE + 4, DOBJ_SCALE + 8
	.word   ((\place) << 8) | (127 + 31 - 16 - 12 - 1)
	.endr
.Ltake_reciprocals:
	.word   gNdsFtPoseRecipQ30
	.size ndsFtPoseTakeJoints, .-ndsFtPoseTakeJoints

/* u32 ndsFtPoseAttach(NdsFtPose *pose, void **figatree, const u8 *base,
 *     u32 size, u32 frame_bits)
 *
 * The joints' scripts from the slot table (nds_ft_pose.c, ndsFtPoseScripts);
 * how many there are.
 *
 * r0 the joint, r1 the slot word, r2 the base, r3 the last offset, r4 a due
 * joint's wait, r5 its place, r6 the script, r7 the frame, r8 the DObj, r9 its
 * parts, r10 the joints left, r11 the count. */
	.section .text.ndsFtPoseAttach,"ax",%progbits
	.align 2
	.global ndsFtPoseAttach
	.type ndsFtPoseAttach,%function
ndsFtPoseAttach:
	push    {r1, r4-r11, lr}
	ldr     r7, [sp, #40]
	ldr     r5, [r0, #POSE_DUE]
	ldrb    r10, [r0, #POSE_COUNT]
	ldr     r0, [r0, #POSE_JOINTS]
	sub     r3, r3, #4
	mov     r4, #0
	mov     r11, #0
	mvn     r12, #(~ANIM_CHANGED)
	mov     lr, #1
.Lattach:
	ldr     r6, [r1], #4
	ldr     r8, [r0]
	cmp     r6, #0
	ldr     r9, [r8, #DOBJ_PARTS]
	beq     .Lattach_none
	cmp     r6, r3
	tstls   r6, #3
	bne     .Lattach_odd
	add     r6, r2, r6
.Lattach_script:
	stmib   r0, {r6, r7}                    @ the cursor, the frame
	str     r4, [r5], #4
	str     r6, [r8, #DOBJ_ANIM_JOINT]
	str     r12, [r8, #DOBJ_ANIM_WAIT]
	str     r7, [r8, #DOBJ_ANIM_FRAME]
	strb    lr, [r9, #PARTS_HAVE_ANIM]
	add     r11, r11, #1
.Lattach_next:
	add     r0, r0, #JOINT_SIZE
	subs    r10, r10, #1
	bne     .Lattach
	mov     r0, r11
	pop     {r1, r4-r11, pc}

.Lattach_none:
	str     r6, [r0, #JOINT_SCRIPT]
	mvn     r6, #(~STOPPED)
	str     r6, [r5], #4
	mvn     r6, #(~ANIM_NULL)
	str     r6, [r8, #DOBJ_ANIM_WAIT]
	strb    r4, [r9, #PARTS_HAVE_ANIM]
	b       .Lattach_next

	/* Not an offset into the clip, or an odd one. */
.Lattach_odd:
	push    {r0-r3, r12, lr}
	ldr     r0, [sp, #24]
	mov     r1, r6
	bl      ndsFtPoseScriptOf
	mov     r6, r0
	pop     {r0-r3, r12, lr}
	cmp     r6, #0
	bne     .Lattach_script
	b       .Lattach_none
	.size ndsFtPoseAttach, .-ndsFtPoseAttach
	.section .note.GNU-stack,"",%progbits
