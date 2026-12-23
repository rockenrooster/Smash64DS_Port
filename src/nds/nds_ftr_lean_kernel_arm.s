/* The fighter joint kernel in ARM state in ITCM: some 105 joints a frame with four
 * fighters, the draw's hottest loop. What it computes, and why so, stands at the
 * head of nds_ftr_lean_kernel.c; its C form there is what the host builds, and
 * scripts/fighters/test_lean_kernel_arm.py runs the two against each other, bit for
 * bit. By hand since 2026-12-23: the compiler kept some forty values a joint on the
 * stack. */

	.syntax unified
	.arch armv5te
	.arm

	/* NDSFtrLeanJoint */
	.equ JOINT_SIZE, 12
	.equ JOINT_BINDING, 9
	.equ KIND_PARTS, 0x10000                /* in the word of its bytes */
	/* DObj */
	.equ DOBJ_PARENT, 20
	.equ DOBJ_TRANSLATE, 28
	.equ DOBJ_ROTATE, 48
	.equ DOBJ_SCALE, 64
	/* NDSFtrLeanWorld */
	.equ WORLD_SIZE, 32
	.equ WORLD_B0, 0
	.equ WORLD_B1, 4
	.equ WORLD_B2, 8
	.equ WORLD_Z01, 12
	.equ WORLD_Z2, 16
	.equ WORLD_T, 20
	/* The frame: a world a depth and one for the parent of the roots, the site of
	 * a joint that has none, the rows of a local (three cells and a scale), and what
	 * the loop would else keep in registers. */
	.equ FRAME_UNUSED, 21 * WORLD_SIZE
	.equ FRAME_CELLS, FRAME_UNUSED + 48
	.equ FRAME_ROW, FRAME_CELLS + 48
	.equ FRAME_JOINT, FRAME_ROW + 4
	.equ FRAME_END, FRAME_JOINT + 4
	.equ FRAME_SITES, FRAME_JOINT + 8
	.equ FRAME_SHIFT, FRAME_JOINT + 12
	.equ FRAME_MASK, FRAME_JOINT + 16
	.equ FRAME_WORLDS, FRAME_JOINT + 20
	.equ FRAME_KIND, FRAME_JOINT + 24
	.equ FRAME_TURNS, FRAME_JOINT + 28
	.equ FRAME_ACCUM, FRAME_JOINT + 40
	.equ FRAME_SIZE, 1072
	.equ ARG_MASK, FRAME_SIZE + 40
	.equ ARG_X, ARG_MASK + 4
	.equ ARG_Y, ARG_MASK + 8
	.equ ARG_LOCKS, ARG_MASK + 12
	.equ ARG_SLOW, ARG_MASK + 16

	.equ ONE, 0x3f800000
	.equ HALF, 0x2000                       /* of a unit of Q12, at Q26 */

	/* binary32 to fixed point (ndsArmFixed): `bias` less the exponent is the
	 * shift, and one past 31 gives 0. Leaves its sign in C, for signed. */
	.macro fixed value, e, bias
	movs    \e, \value, lsl #1
	mov     \value, \value, lsl #8
	orr     \value, \value, #0x80000000
	sub     \e, \bias, \e, lsr #24
	mov     \value, \value, lsr \e
	.endm

	/* Sine and cosine, Q15, of the angle in r12 (ndsArmAngleIndex, ndsArmSinCos).
	 * r1 4096ths of a turn a radian, r2 and r3 the quarter's first and last. */
	.macro turn s, c, next
	movs    r10, r12, lsl #1
	mov     r12, r12, lsl #8
	orr     r12, r12, #0x80000000
	umull   \s, \c, r12, r1
	mov     r10, r10, lsr #24
	rsb     r10, r10, #148
	mov     r12, \c, lsr r10
	rsbcs   r12, r12, #0
	mov     r10, r12, lsl #22
	mov     r10, r10, lsr #21
	ldrh    \s, [r2, r10]
	ldrh    \c, [r3, -r10]
	movs    r12, r12, lsl #21               /* N a quarter more, C a half */
	sub     \s, \s, \s, lsr #15             /* 1.0 is 32,767 */
	sub     \c, \c, \c, lsr #15
	movmi   r12, \s
	movmi   \s, \c
	rsbmi   \c, r12, #0
	.if \next
	ldr     r12, [r9, #\next]
	.endif
	rsbcs   \s, \s, #0
	rsbcs   \c, \c, #0
	.endm

	/* A row of local x parent into r0, r9 and r10: its cells the high halves
	 * (Q14) of r1, r2 and r7, the parent's basis r3 r4 r5 r6 r8, the sums on top
	 * of r12. */
	.macro row
	smlatb  r0, r1, r3, r12
	smlatt  r9, r1, r3, r12
	smlatb  r10, r1, r6, r12
	smlatb  r0, r2, r4, r0
	smlatt  r9, r2, r4, r9
	smlatt  r10, r2, r6, r10
	smlatb  r0, r7, r5, r0
	smlatt  r9, r7, r5, r9
	smlatb  r10, r7, r8, r10
	.endm
	.macro down
	mov     r0, r0, asr #14
	mov     r9, r9, asr #14
	mov     r10, r10, asr #14
	.endm

	.section .itcm.ftr_lean,"ax",%progbits
	.align 2

/* s32 ndsFtrLeanKernelCompose(const NDSFtrLeanJoint *joint, u32 joint_count,
 *     u32 *const *mv_sites, NDSRendererMatrix20p12 *binding_worlds,
 *     u32 world_mask, s32 shuffle_x, s32 shuffle_y, u32 locks,
 *     NDSFtrLeanSlowLocalFn slow) */
.Lturns:
	.word   0xa2f9836e                      /* 4096 / 2 pi, at 2^22 */
	.word   gNdsFtrLeanSinHalf              /* the quarter's first and last */
	.word   gNdsFtrLeanSinHalf + 0x7fe
.Lsquare:
	.word   0x3fff0001                      /* 32,767 squared */

	.global ndsFtrLeanKernelCompose
	.type ndsFtrLeanKernelCompose,%function
ndsFtrLeanKernelCompose:
	cmp     r1, #0
	moveq   r0, #0
	bxeq    lr
	push    {r3-r11, lr}
	sub     sp, sp, #FRAME_SIZE
	add     r1, r1, r1, lsl #1
	add     r1, r0, r1, lsl #2
	str     r0, [sp, #FRAME_JOINT]
	str     r1, [sp, #FRAME_END]
	str     r2, [sp, #FRAME_SITES]
	str     r3, [sp, #FRAME_WORLDS]
	adr     r12, .Lturns
	ldmia   r12, {r4, r5, r6}
	str     r4, [sp, #FRAME_TURNS]
	str     r5, [sp, #(FRAME_TURNS + 4)]
	str     r6, [sp, #(FRAME_TURNS + 8)]
	ldrh    r12, [r6]                       /* 1.0 once it is filled */
	cmp     r12, #0
	bleq    ndsFtrLeanSinHalfFill
	/* A site's row 3 crosses the world-unit seam (Q12 to Q4); a VTX_10 list's
	 * corners are 4x or 2x their VTX_16 value, and so is its row 3. */
	ldr     r4, [sp, #ARG_MASK]
	mov     r5, #8
	tst     r4, #0x20000000                 /* NDS_FTR_LEAN_SITES_VTX10H */
	movne   r5, #7
	tst     r4, #0x40000000                 /* NDS_FTR_LEAN_SITES_VTX10 */
	movne   r5, #6
	bic     r4, r4, #0xe0000000             /* NDS_FTR_LEAN_SITES_WORLDS */
	str     r5, [sp, #FRAME_SHIFT]
	str     r4, [sp, #FRAME_MASK]
	/* A world's translation only ever adds to its parent's, so what every site
	 * must carry -- the hitlag shake and the rounding -- goes in once, here. */
	ldr     r8, [sp, #ARG_X]
	ldr     r9, [sp, #ARG_Y]
	mov     r10, #1
	mov     r10, r10, lsl r5
	mov     r10, r10, lsr #1
	add     r8, r8, r10
	add     r9, r9, r10
	mov     r3, #0x1000
	mov     r4, #0x10000000
	mov     r5, #0
	mov     r6, #0
	mov     r7, #0x1000
	stmia   sp, {r3-r10}
	mov     r3, #0x10000                    /* NDS_FTR_LEAN_ACCUM_ONE */
	str     r3, [sp, #FRAME_ACCUM]
	str     r3, [sp, #(FRAME_ACCUM + 4)]
	str     r3, [sp, #(FRAME_ACCUM + 8)]
	ldr     r4, [sp, #ARG_LOCKS]            /* with them no joint is plain */
	mov     r3, #KIND_PARTS
	cmp     r4, #0
	movne   r3, #0xff
	str     r3, [sp, #FRAME_KIND]
	ldr     r0, [sp, #FRAME_JOINT]

.Ljoint:
	ldmia   r0!, {r9, r10, r11}             /* dobj, its parent then, its bytes */
	ldr     r1, [sp, #FRAME_KIND]
	str     r0, [sp, #FRAME_JOINT]
	ldr     r12, [r9, #DOBJ_PARENT]
	and     lr, r11, #0xff
	and     r2, r11, #0xff0000
	add     lr, sp, lr, lsl #5              /* its parent's world */
	and     r11, r11, #0xff00
	cmp     r11, #0xff00
	ldrne   r3, [sp, #FRAME_SITES]
	addeq   r11, sp, #FRAME_UNUSED
	ldrne   r11, [r3, r11, lsr #6]          /* its site */
	cmp     r12, r10
	cmpeq   r2, r1
	bne     .Lodd

	ldmia   lr, {r0-r7}
	ldr     r8, [r9, #DOBJ_TRANSLATE]
	mov     r12, #142                       /* Q16 */
	fixed   r8, r10, r12
	ldr     r10, [r9, #(DOBJ_TRANSLATE + 4)]
	rsbcs   r8, r8, #0
	smlawb  r5, r8, r0, r5
	smlawt  r6, r8, r0, r6
	smlawb  r7, r8, r3, r7
	fixed   r10, r8, r12
	ldr     r8, [r9, #(DOBJ_TRANSLATE + 8)]
	rsbcs   r10, r10, #0
	smlawb  r5, r10, r1, r5
	smlawt  r6, r10, r1, r6
	smlawt  r7, r10, r3, r7
	fixed   r8, r10, r12
	ldr     r12, [sp, #FRAME_SHIFT]
	rsbcs   r8, r8, #0
	smlawb  r5, r8, r2, r5
	smlawt  r6, r8, r2, r6
	smlawb  r7, r8, r4, r7
	str     r5, [lr, #(WORLD_SIZE + WORLD_T)]
	str     r6, [lr, #(WORLD_SIZE + WORLD_T + 4)]
	str     r7, [lr, #(WORLD_SIZE + WORLD_T + 8)]
	mov     r5, r5, asr r12
	mov     r6, r6, asr r12
	mov     r7, r7, asr r12
	add     r10, r11, #36
	stmia   r10, {r5, r6, r7}

	ldr     r12, [r9, #DOBJ_ROTATE]
	ldr     r10, [r9, #(DOBJ_ROTATE + 4)]
	ldr     r1, [sp, #FRAME_TURNS]
	ldr     r2, [sp, #(FRAME_TURNS + 4)]
	ldr     r3, [sp, #(FRAME_TURNS + 8)]
	orr     r10, r10, r12
	movs    r10, r10, lsl #1
	beq     .Lflat
	turn    r4, r5, (DOBJ_ROTATE + 4)
	turn    r6, r7, (DOBJ_ROTATE + 8)
	turn    r8, r0, 0
	/* The local's rows, of the sines r4 r6 r8 and the cosines r5 r7 r0 of its
	 * three angles (syMatrixTraRotRpyRSca): two wait in the frame. */
	smulbb  r1, r7, r0
	smulbb  r2, r7, r8
	rsb     r3, r6, #0
	mov     r3, r3, lsl #15
	str     r1, [sp, #FRAME_CELLS]
	str     r2, [sp, #(FRAME_CELLS + 4)]
	str     r3, [sp, #(FRAME_CELLS + 8)]
	smulbb  r3, r4, r7
	smulbb  r7, r5, r7
	smulbb  r10, r4, r6
	smulbb  r6, r5, r6
	str     r3, [sp, #(FRAME_CELLS + 24)]
	mov     r10, r10, asr #15
	smulbb  r1, r10, r0
	smulbb  r2, r10, r8
	smulbb  r3, r5, r8
	smlabb  r2, r5, r0, r2
	mov     r6, r6, asr #15
	sub     r1, r1, r3
	str     r1, [sp, #(FRAME_CELLS + 16)]
	str     r2, [sp, #(FRAME_CELLS + 20)]
	smulbb  r1, r6, r0
	smulbb  r2, r6, r8
	smulbb  r3, r4, r0
	smlabb  r1, r4, r8, r1
	ldr     r4, [r9, #DOBJ_SCALE]
	ldr     r5, [r9, #(DOBJ_SCALE + 4)]
	ldr     r6, [r9, #(DOBJ_SCALE + 8)]
	sub     r2, r2, r3
	cmp     r4, #ONE
	cmpeq   r5, #ONE
	cmpeq   r6, #ONE
	bne     .Lscaled

	ldmia   lr, {r3, r4, r5, r6, r8}
	mov     r12, #HALF
	row                                     /* the third, still in place */
	down
	ldr     r1, [sp, #FRAME_CELLS]
	ldr     r2, [sp, #(FRAME_CELLS + 4)]
	add     r7, r11, #24
	strh    r0, [lr, #(WORLD_SIZE + WORLD_B2)]
	strh    r9, [lr, #(WORLD_SIZE + WORLD_B2 + 2)]
	str     r10, [lr, #(WORLD_SIZE + WORLD_Z2)]
	stmia   r7, {r0, r9, r10}
	ldr     r7, [sp, #(FRAME_CELLS + 8)]
	row
	down
	ldr     r1, [sp, #(FRAME_CELLS + 16)]
	ldr     r2, [sp, #(FRAME_CELLS + 20)]
	ldr     r7, [sp, #(FRAME_CELLS + 24)]
	strh    r0, [lr, #(WORLD_SIZE + WORLD_B0)]
	strh    r9, [lr, #(WORLD_SIZE + WORLD_B0 + 2)]
	strh    r10, [lr, #(WORLD_SIZE + WORLD_Z01)]
	stmia   r11!, {r0, r9, r10}
	row
	down
.Lsecond_row:
	strh    r0, [lr, #(WORLD_SIZE + WORLD_B1)]
	strh    r9, [lr, #(WORLD_SIZE + WORLD_B1 + 2)]
	strh    r10, [lr, #(WORLD_SIZE + WORLD_Z01 + 2)]
	stmia   r11, {r0, r9, r10}

	/* (r11 the site's second row.) */
.Ljoint_done:
	ldr     r12, [sp, #FRAME_MASK]
	ldr     r0, [sp, #FRAME_JOINT]
	ldr     r1, [sp, #FRAME_END]
	cmp     r12, #0
	bne     .Lworld
.Lnext:
	cmp     r0, r1
	bne     .Ljoint
	mov     r0, #1
.Lreturn:
	add     sp, sp, #FRAME_SIZE
	pop     {r3-r11, pc}

	/* A joint that turns about its last axis alone, as a knee or an elbow: the
	 * other two angles have a sine of 0 and a cosine of 32,767, and a cell with
	 * such a sine is 0. */
.Lflat:
	ldr     r12, [r9, #(DOBJ_ROTATE + 8)]
	ldr     r4, [r9, #DOBJ_SCALE]
	ldr     r5, [r9, #(DOBJ_SCALE + 4)]
	ldr     r6, [r9, #(DOBJ_SCALE + 8)]
	turn    r8, r0, 0
	ldr     r7, .Lsquare
	rsb     r1, r0, r0, lsl #15
	rsb     r2, r8, r8, lsl #15
	cmp     r4, #ONE
	cmpeq   r5, #ONE
	cmpeq   r6, #ONE
	bne     .Lflat_scaled
	ldmia   lr, {r3, r4, r5, r6, r8}
	mov     r12, #HALF
	smlatb  r0, r7, r5, r12
	smlatt  r9, r7, r5, r12
	smlatb  r10, r7, r8, r12
	add     r7, r11, #24
	down
	strh    r0, [lr, #(WORLD_SIZE + WORLD_B2)]
	strh    r9, [lr, #(WORLD_SIZE + WORLD_B2 + 2)]
	str     r10, [lr, #(WORLD_SIZE + WORLD_Z2)]
	stmia   r7, {r0, r9, r10}
	smlatb  r0, r1, r3, r12
	smlatt  r9, r1, r3, r12
	smlatb  r10, r1, r6, r12
	smlatb  r0, r2, r4, r0
	smlatt  r9, r2, r4, r9
	smlatt  r10, r2, r6, r10
	rsb     r2, r2, #0
	down
	strh    r0, [lr, #(WORLD_SIZE + WORLD_B0)]
	strh    r9, [lr, #(WORLD_SIZE + WORLD_B0 + 2)]
	strh    r10, [lr, #(WORLD_SIZE + WORLD_Z01)]
	stmia   r11!, {r0, r9, r10}
	smlatb  r0, r2, r3, r12
	smlatt  r9, r2, r3, r12
	smlatb  r10, r2, r6, r12
	smlatb  r0, r1, r4, r0
	smlatt  r9, r1, r4, r9
	smlatt  r10, r1, r6, r10
	down
	b       .Lsecond_row

	/* The cells the long way would have made. */
.Lflat_scaled:
	mov     r3, #0
	rsb     r12, r2, #0
	str     r1, [sp, #FRAME_CELLS]
	str     r2, [sp, #(FRAME_CELLS + 4)]
	str     r3, [sp, #(FRAME_CELLS + 8)]
	str     r12, [sp, #(FRAME_CELLS + 16)]
	str     r1, [sp, #(FRAME_CELLS + 20)]
	str     r3, [sp, #(FRAME_CELLS + 24)]
	mov     r1, #0
	mov     r2, #0

	/* A joint with a scale (r4 r5 r6): each row at Q26 takes its own, Q12, before
	 * it is rounded. The third row's cells are r1 r2 r7. */
.Lscaled:
	str     r1, [sp, #(FRAME_CELLS + 32)]
	str     r2, [sp, #(FRAME_CELLS + 36)]
	str     r7, [sp, #(FRAME_CELLS + 40)]
	mov     r12, #146                       /* Q12 */
	fixed   r4, r0, r12
	rsbcs   r4, r4, #0
	str     r4, [sp, #(FRAME_CELLS + 12)]
	fixed   r5, r0, r12
	rsbcs   r5, r5, #0
	str     r5, [sp, #(FRAME_CELLS + 28)]
	fixed   r6, r0, r12
	rsbcs   r6, r6, #0
	str     r6, [sp, #(FRAME_CELLS + 44)]
	ldmia   lr, {r3, r4, r5, r6, r8}
	add     r12, sp, #FRAME_CELLS
.Lscaled_row:
	ldmia   r12, {r1, r2, r7}
	str     r12, [sp, #FRAME_ROW]
	mov     r12, #0
	row
	ldr     r12, [sp, #FRAME_ROW]
	mov     r2, #HALF
	ldr     r1, [r12, #12]
	smulwb  r0, r0, r1
	smulwb  r9, r9, r1
	smulwb  r10, r10, r1
	add     r0, r2, r0, lsl #4
	add     r9, r2, r9, lsl #4
	add     r10, r2, r10, lsl #4
	down
	stmia   r11!, {r0, r9, r10}
	stmia   r12!, {r0, r9, r10}
	add     r12, r12, #4
	add     r1, sp, #(FRAME_CELLS + 48)
	cmp     r12, r1
	bne     .Lscaled_row
	/* (The rows lie where their cells did.) */
	sub     r11, r11, #24
	.irp    n, 0, 1
	ldr     r0, [sp, #(FRAME_CELLS + 16 * \n)]
	ldr     r1, [sp, #(FRAME_CELLS + 16 * \n + 4)]
	ldr     r2, [sp, #(FRAME_CELLS + 16 * \n + 8)]
	strh    r0, [lr, #(WORLD_SIZE + WORLD_B0 + 4 * \n)]
	strh    r1, [lr, #(WORLD_SIZE + WORLD_B0 + 4 * \n + 2)]
	strh    r2, [lr, #(WORLD_SIZE + WORLD_Z01 + 2 * \n)]
	.endr
	strh    r9, [lr, #(WORLD_SIZE + WORLD_B2 + 2)]
	ldr     r0, [sp, #(FRAME_CELLS + 32)]
	str     r10, [lr, #(WORLD_SIZE + WORLD_Z2)]
	strh    r0, [lr, #(WORLD_SIZE + WORLD_B2)]
	b       .Ljoint_done

	/* Re-parented: the caller builds the table again. Else a joint without a plain
	 * transform, or one under an animation lock:
	 * ndsFtrLeanRareJoint(joint, parent, out, accum, site, shift, slow). */
.Lodd:
	cmp     r12, r10
	movne   r0, #0
	bne     .Lreturn
	mov     r5, lr
	mov     r7, r11
	ldr     r8, [sp, #FRAME_SHIFT]
	ldr     r9, [sp, #ARG_SLOW]
	sub     r3, lr, sp                      /* 32 a depth */
	add     r3, r3, r3, lsl #1
	add     r3, sp, r3, lsr #3
	add     r3, r3, #FRAME_ACCUM
	sub     r0, r0, #JOINT_SIZE
	mov     r1, lr
	add     r2, lr, #WORLD_SIZE
	push    {r7, r8, r9, r10}
	bl      ndsFtrLeanRareJoint
	add     sp, sp, #16
	mov     lr, r5
	add     r11, r11, #12
	cmp     r0, #0
	bne     .Ljoint_done
	b       .Lreturn

	/* A texgen root's world too, where the mask r12 has its bit. */
.Lworld:
	ldrb    r2, [r0, #(JOINT_BINDING - JOINT_SIZE)]
	cmp     r2, #29
	bhs     .Lnext
	mov     r12, r12, lsr r2
	tst     r12, #1
	beq     .Lnext
	ldr     r0, [sp, #FRAME_WORLDS]
	sub     r1, r11, #12
	add     r0, r0, r2, lsl #6
	add     r2, lr, #(WORLD_SIZE + WORLD_T)
	bl      ndsFtrLeanStoreWorld
	ldr     r0, [sp, #FRAME_JOINT]
	ldr     r1, [sp, #FRAME_END]
	b       .Lnext

	.size ndsFtrLeanKernelCompose, .-ndsFtrLeanKernelCompose
