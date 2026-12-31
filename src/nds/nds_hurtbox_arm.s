/* The hit search's batch kernel in ARM state in ITCM (src/port/
 * nds_hurtbox_reject.c, "THE VICTIM'S BOXES"): a victim's joint from its
 * parent's, a hurtbox on its joint, and one attack against all of a victim's
 * boxes. Rotations are 16 bits, so a product is one cycle. nds_hurtbox_reject.c
 * asserts the offsets below. */

	.syntax unified
	.arch armv5te
	.arm

	/* NDSHbNode */
	.equ NODE_ROWS, 12
	.equ NODE_DOBJ, 48
	/* DObj, FTParts, FTDamageColl */
	.equ DOBJ_TRANSLATE, 0x1c
	.equ DOBJ_ROTATE, 0x30
	.equ DOBJ_SCALE, 0x40
	.equ PARTS_MODE, 0
	.equ PARTS_LOCAL, 0x10
	.equ COLL_OFFSET, 0x14
	.equ COLL_SIZE, 0x20
	/* NDSHbVictimBox */
	.equ BOX_FACE, 36
	.equ BOX_AXIS, 48
	.equ BOX_SIZE, 72
	/* NDSHbRoot */
	.equ ROOT_SCALE, 12

	.equ MARGIN, 4 << 12
	.equ ONE, 0x4000

	.section .itcm.hurtbox,"ax",%progbits
	.align 2

@ r4-r6 = the three floats at r3, Q14, truncated. r9: the least shift that is in
@ range (144 less the exponent). r7, r8 go.
.Lq14x3:
	ldmia	r3, {r4, r5, r6}
	.irp	v, r4, r5, r6
	mov	r7, \v, lsl #1
	mov	r7, r7, lsr #24
	rsb	r7, r7, #144
	cmp	r7, r9
	blt	.Lfail
	movs	r8, \v
	mov	\v, \v, lsl #8
	orr	\v, \v, #0x80000000
	mov	\v, \v, lsr r7
	rsbmi	\v, \v, #0
	.endr
	bx	lr

@ r10-r12 = node r1's place + (r4, r5, r6) carried by its rows. r3, r7-r9 go.
.Lcarry:
	add	r3, r1, #NODE_ROWS
	ldmia	r3!, {r7, r8, r9}
	smulwb	r10, r4, r7
	smulwb	r11, r4, r8
	smulwb	r12, r4, r9
	ldmia	r3!, {r7, r8, r9}
	smlawb	r10, r5, r7, r10
	smlawb	r11, r5, r8, r11
	smlawb	r12, r5, r9, r12
	ldmia	r3, {r7, r8, r9}
	smlawb	r10, r6, r7, r10
	smlawb	r11, r6, r8, r11
	smlawb	r12, r6, r9, r12
	ldmia	r1, {r7, r8, r9}
	add	r10, r10, r7
	add	r11, r11, r8
	add	r12, r12, r9
	bx	lr

@ Both makers' way out with nothing made.
.Lfail:
	mov	r0, #0
.Lout:
	add	sp, sp, #20
	pop	{r4-r11, pc}

@ rd = the sine table's entry `ri` at Q14 (r10: its half in DTCM). r12 goes.
	.macro	SINE	rd, ri
	mov	r12, \ri, lsl #22
	tst	\ri, #0x400
	mvnne	r12, r12
	mov	r12, r12, lsr #22
	add	r12, r10, r12, lsl #1
	ldrh	\rd, [r12]
	tst	\ri, #0x800
	mov	\rd, \rd, lsr #1
	rsbne	\rd, \rd, #0
	.endm

@ Rows a and b turned by lr (sine << 16 | cosine): a = c a + s b, b = c b - s a.
@ r1 and r3 go.
	.macro	TURN1	a, b
	smulbb	r1, lr, \b
	smultb	r3, lr, \a
	sub	r1, r1, r3
	smulbb	r3, lr, \a
	smlatb	r3, lr, \b, r3
	mov	\b, r1, asr #14
	mov	\a, r3, asr #14
	.endm

	.macro	TURN	a0, a1, a2, b0, b1, b2
	TURN1	\a0, \b0
	TURN1	\a1, \b1
	TURN1	\a2, \b2
	.endm

@ int ndsHbNodeMake(NDSHbNode *node, const NDSHbNode *parent, const DObj *dobj,
@                   const FTParts *parts, sb32 lock, NDSHbRoot *root)
@ `dobj`'s node from its parent's; for the root (parent NULL) also *root, its
@ translation and size, which the node leaves out. 0: no boxes below this joint.
	.global	ndsHbNodeMake
	.type	ndsHbNodeMake, %function
ndsHbNodeMake:
	push	{r4-r11, lr}
	sub	sp, sp, #20			@ x, y, z turns; parent; parts
	.equ	LOCK, 56
	.equ	ROOT, 60
	str	r2, [r0, #NODE_DOBJ]
	ldr	r12, [r3, #PARTS_MODE]
	str	r1, [sp, #12]
	cmp	r12, #0
	bne	.Lcached
@ Each angle's index, as ndsHbAngleIndex takes it, and its sine and cosine.
	ldr	r9, =0xa2f98300
	ldr	r10, =gNdsFtrLeanSinHalf
	mov	r3, sp
1:	ldr	r4, [r2, #DOBJ_ROTATE]
	mov	r11, #ONE
	mov	r5, r4, lsl #1
	mov	r5, r5, lsr #24
	cmp	r5, #116
	ble	2f
	cmp	r5, #140
	bgt	.Lfail
	mov	r6, r4, lsl #8
	orr	r6, r6, #0x80000000
	umull	r7, r8, r6, r9
	rsb	r5, r5, #148
	cmp	r4, #0
	mov	r8, r8, lsr r5
	rsblt	r8, r8, #0
	SINE	r11, r8
	add	r8, r8, #0x400
	SINE	lr, r8
	mov	lr, lr, lsl #16
	mov	r11, r11, lsl #16
	orr	r11, r11, lr, lsr #16
2:	str	r11, [r3], #4
	add	r2, r2, #4
	add	r12, sp, #12
	cmp	r3, r12
	bne	1b
	sub	r2, r2, #12
	add	r3, r2, #DOBJ_TRANSLATE
	cmp	r1, #0
	beq	.Lroot
	mov	r9, #6				@ below 4,096 units
	bl	.Lq14x3
	bl	.Lcarry
	stmia	r0, {r10, r11, r12}
	add	r1, r1, #NODE_ROWS
	ldmia	r1, {r4-r12}
@ The local is Rx Ry Rz on row vectors: each turns two of the parent's rows.
.Lturn:
	ldr	lr, [sp, #8]
	cmp	lr, #ONE
	beq	1f
	TURN	r4, r5, r6, r7, r8, r9
1:	ldr	lr, [sp, #4]
	cmp	lr, #ONE
	beq	1f
	TURN	r10, r11, r12, r4, r5, r6
1:	ldr	lr, [sp, #0]
	cmp	lr, #ONE
	beq	1f
	TURN	r7, r8, r9, r10, r11, r12
1:	ldr	r1, [sp, #12]
	add	r3, r0, #NODE_ROWS
	stmia	r3, {r4-r12}
	cmp	r1, #0
	beq	2f				@ the root's scale is in *root
	add	r3, r2, #DOBJ_SCALE
	ldmia	r3, {r4, r5, r6}
	eor	r4, r4, #0x3f800000
	eor	r5, r5, #0x3f800000
	eor	r6, r6, #0x3f800000
	orr	r4, r4, r5
	orrs	r4, r4, r6
	bne	3f
2:	mov	r0, #1
	b	.Lout
3:	mov	r1, r2
	ldr	r2, [sp, #LOCK]
	add	sp, sp, #20
	pop	{r4-r11, lr}
	b	ndsHbNodeScale
.Lroot:
	mov	r9, #2				@ within 65,536 units
	bl	.Lq14x3
	ldr	r1, [sp, #ROOT]
	mov	r4, r4, asr #2
	mov	r5, r5, asr #2
	mov	r6, r6, asr #2
	stmia	r1!, {r4, r5, r6}
	add	r3, r2, #DOBJ_SCALE
	mov	r9, #16				@ below four, one for all axes
	bl	.Lq14x3
	.irp	v, r4, r5, r6			@ a mirrored axis is the caller's
	cmp	\v, #0
	rsblt	\v, \v, #0
	.endr
	cmp	r4, r5
	cmpeq	r4, r6
	bne	.Lfail
	cmp	r4, #ONE / 4
	blt	.Lfail
	str	r4, [r1]
	mov	r4, #0
	mov	r5, #0
	mov	r6, #0
	stmia	r0, {r4, r5, r6}
	mov	r4, #ONE
	mov	r7, #0
	mov	r8, #ONE
	mov	r9, #0
	mov	r10, #0
	mov	r11, #0
	mov	r12, #ONE
	b	.Lturn

@ The source's own cached local: a joint the motion locks (ftParamSetAnimLocks),
@ or one the float walk has filled. Not on the lock walk.
.Lcached:
	ldr	r12, [sp, #LOCK]
	cmp	r12, #0
	bne	.Lfail
	cmp	r1, #0
	beq	.Lcached_root
	str	r3, [sp, #16]
	add	r3, r3, #PARTS_LOCAL + 48
	mov	r9, #6
	bl	.Lq14x3
	bl	.Lcarry
	stmia	r0, {r10, r11, r12}
	ldr	r3, [sp, #16]
	add	r3, r3, #PARTS_LOCAL
	add	r2, r0, #NODE_ROWS
1:	mov	r9, #17				@ cells below two
	bl	.Lq14x3
	add	r7, r1, #NODE_ROWS
	ldmia	r7!, {r8, r9, r10}
	smulbb	r11, r4, r8
	smulbb	r12, r4, r9
	smulbb	lr, r4, r10
	ldmia	r7!, {r8, r9, r10}
	smlabb	r11, r5, r8, r11
	smlabb	r12, r5, r9, r12
	smlabb	lr, r5, r10, lr
	ldmia	r7, {r8, r9, r10}
	smlabb	r11, r6, r8, r11
	smlabb	r12, r6, r9, r12
	smlabb	lr, r6, r10, lr
	mov	r11, r11, asr #14
	mov	r12, r12, asr #14
	mov	lr, lr, asr #14
	stmia	r2!, {r11, r12, lr}
	add	r3, r3, #16
	add	r7, r0, #NODE_ROWS + 36
	cmp	r2, r7
	bne	1b
	add	sp, sp, #20
	pop	{r4-r11, lr}
	b	ndsHbNodeColumns
.Lcached_root:
	mov	r1, r2
	mov	r2, r3
	ldr	r3, [sp, #ROOT]
	add	sp, sp, #20
	pop	{r4-r11, lr}
	b	ndsHbNodeRoot
	.ltorg
	.size	ndsHbNodeMake, .-ndsHbNodeMake

@ int ndsHbBoxMake(NDSHbVictimBox *box, const NDSHbNode *node,
@                  const FTDamageColl *coll, const NDSHbRoot *root)
@ The hurtbox `coll` on `node`. 0: a value is outside the guards. 2: the rows are
@ scaled, and what follows from their lengths is the caller's to put right.
	/* Main RAM since the choice of 2026-12-23: its 560 B hold more there. */
	.section .text.ndsHbBoxMake,"ax",%progbits
	.align	2
	.global	ndsHbBoxMake
	.type	ndsHbBoxMake, %function
ndsHbBoxMake:
	push	{r4-r11, lr}
	sub	sp, sp, #20			@ root, the row loop's end, result
	str	r3, [sp]
	mov	r3, #1
@ Rows whose squares are from 1/128 short of one to 1/512 over are the faces'
@ normals as they are.
	add	r12, r1, #NODE_ROWS
	ldmia	r12, {r4-r12}
	.macro	UNIT	x, y, z
	smulbb	lr, \x, \x
	smlabb	lr, \y, \y, lr
	smlabb	lr, \z, \z, lr
	sub	lr, lr, #0x0fe00000
	cmp	lr, #0x00280000
	movhi	r3, #2
	.endm
	UNIT	r4, r5, r6
	UNIT	r7, r8, r9
	UNIT	r10, r11, r12
	str	r3, [sp, #8]
	.macro	PACK	rd, x, y
	mov	\x, \x, lsl #16
	mov	\y, \y, lsl #16
	orr	\rd, \y, \x, lsr #16
	.endm
	PACK	r4, r4, r5
	PACK	r5, r6, r7
	PACK	r6, r8, r9
	PACK	r7, r10, r11
	mov	r8, r12
	add	r12, r0, #BOX_AXIS
	stmia	r12, {r4, r5, r6, r7, r8}
@ The center: the joint's place and the offset its rows carry, scaled, on the
@ root's, and within 32,768 units of it.
	add	r3, r2, #COLL_OFFSET
	mov	r9, #6
	bl	.Lq14x3
	bl	.Lcarry
	ldr	r3, [sp]
	add	r7, r10, #0x08000000
	cmp	r7, #0x10000000
	addlo	r7, r11, #0x08000000
	cmplo	r7, #0x10000000
	addlo	r7, r12, #0x08000000
	cmplo	r7, #0x10000000
	bhs	.Lfail
@ A size from two on is past a signed halfword (Giant Donkey Kong's is two: as
@ minus two it turned his boxes inside out, and nothing hit him). So the factor
@ is the size less two, and twice the value is added: the same to the last bit.
	ldmia	r3, {r4, r5, r6, r9}
	sub	r9, r9, #2 * ONE
	mov	r10, r10, lsl #2
	mov	r11, r11, lsl #2
	mov	r12, r12, lsl #2
	smlawb	r4, r10, r9, r4
	smlawb	r5, r11, r9, r5
	smlawb	r6, r12, r9, r6
	add	r4, r4, r10, asr #1
	add	r5, r5, r11, asr #1
	add	r6, r6, r12, asr #1
	mov	r4, r4, lsl #1
	mov	r5, r5, lsl #1
	mov	r6, r6, lsl #1
	stmia	r0!, {r4, r5, r6}
@ Its reach along each axis: |row| . size, and |row| . 1 for the radius. A size
@ is no smaller than its magnitude's bits say: its sign goes.
	add	r1, r1, #NODE_ROWS
	add	r2, r2, #COLL_SIZE
	add	r12, r0, #12
	str	r12, [sp, #4]
	mov	r8, #8				@ the truncations below
	mov	r9, #8
	mov	r10, #8
	mov	r11, #0
	mov	r3, #0
	mov	r7, #0
1:	ldr	r12, [r2], #4
	mov	lr, r12, lsl #1
	mov	lr, lr, lsr #24
	rsb	lr, lr, #144
	cmp	lr, #6
	blt	.Lfail
	mov	r12, r12, lsl #8
	orr	r12, r12, #0x80000000
	mov	r12, r12, lsr lr
	ldmia	r1!, {r4, r5, r6}
	str	r12, [r0, #BOX_FACE - 12]
	add	r0, r0, #4
	cmp	r4, #0
	rsblt	r4, r4, #0
	cmp	r5, #0
	rsblt	r5, r5, #0
	cmp	r6, #0
	rsblt	r6, r6, #0
	smlawb	r8, r12, r4, r8
	smlawb	r9, r12, r5, r9
	smlawb	r10, r12, r6, r10
	add	r11, r11, r4
	add	r3, r3, r5
	add	r7, r7, r6
	ldr	lr, [sp, #4]
	cmp	r0, lr
	bne	1b
	sub	r0, r0, #12
	ldr	lr, [sp]
	ldr	lr, [lr, #ROOT_SCALE]
	sub	lr, lr, #2 * ONE		@ as above
	.irp	v, r8, r9, r10
	mov	\v, \v, lsl #2
	smulwb	r12, \v, lr
	add	\v, r12, \v, asr #1
	add	\v, \v, #MARGIN
	mov	\v, \v, lsl #1
	.endr
@ Rows 0.4% short of one still need the radius whole.
	.irp	v, r11, r3, r7
	add	\v, \v, \v, asr #7
	mov	\v, \v, asr #1
	add	\v, \v, #4
	.endr
	mov	r12, r3
	stmia	r0!, {r8, r9, r10, r11, r12}
	str	r7, [r0], #4
@ Half each face's distance: the size, scaled, and the margin.
	ldmia	r0, {r4, r5, r6}
	.irp	v, r4, r5, r6
	mov	r7, \v, lsl #1
	smlawb	\v, r7, lr, \v		@ Q14 * Q14 >> 16, doubled: Q13
	mov	\v, \v, asr #1
	add	\v, \v, #MARGIN
	mov	\v, \v, asr #1
	.endr
	stmia	r0, {r4, r5, r6}
	ldr	r0, [sp, #8]
	b	.Lout
	.size	ndsHbBoxMake, .-ndsHbBoxMake

@ u32 ndsHbBoxesMissed(const NDSHbVictimBox *box, u32 boxes, const int32_t *p0)
@ Of `boxes` (bit i: box[i]), those the attack at p0 (its two points and radius,
@ Q12, within the caller's guards) is separated from: on a world axis, by twice
@ the distance of its middle against twice the reaches; or beyond one face, both
@ points.
	/* Main RAM: at most 13 calls a frame in the recorded windows
	 * (linker/nds_hot_text.ld, the thirteenth pack). */
	.section .text.ndsHbBoxesMissed,"ax",%progbits
	.align	2
	.global	ndsHbBoxesMissed
	.type	ndsHbBoxesMissed, %function
ndsHbBoxesMissed:
	push	{r4-r11, lr}
	sub	sp, sp, #52		@ mid, span by axis; 2 p0; 2 p1; missed
	ldmia	r2, {r4-r10}
	mov	r3, r10, lsl #4		@ radius << 4
	add	r11, r4, r7
	subs	r12, r4, r7
	rsblt	r12, r12, #0
	stmia	sp, {r11, r12}
	add	r11, r5, r8
	subs	r12, r5, r8
	rsblt	r12, r12, #0
	add	lr, sp, #8
	stmia	lr!, {r11, r12}
	add	r11, r6, r9
	subs	r12, r6, r9
	rsblt	r12, r12, #0
	stmia	lr!, {r11, r12}
	mov	r4, r4, lsl #1
	mov	r5, r5, lsl #1
	mov	r6, r6, lsl #1
	mov	r7, r7, lsl #1
	mov	r8, r8, lsl #1
	mov	r9, r9, lsl #1
	mov	r10, #0
	stmia	lr, {r4-r10}
	mov	r2, #1
.Lnext:
	movs	r1, r1, lsr #1
	bcc	.Lpassed
	ldmia	r0, {r4-r12}
	.macro	WORLD	center, half, grow, at
	ldr	lr, [sp, #\at]
	subs	\center, lr, \center
	ldr	lr, [sp, #\at + 4]
	rsblt	\center, \center, #0
	add	\half, \half, lr
	smlawb	\half, r3, \grow, \half
	cmp	\center, \half
	bgt	.Lmissed
	.endm
	WORLD	r4, r7, r10, 0
	WORLD	r5, r8, r11, 8
	WORLD	r6, r9, r12, 16
	ldr	r4, [r0, #BOX_FACE]
	cmp	r4, #0
	ble	.Lpassed
	ldmia	r0, {r4, r5, r6}
	add	lr, sp, #24
	ldmia	lr, {r7-r12}
	sub	r7, r7, r4
	sub	r8, r8, r5
	sub	r9, r9, r6
	sub	r10, r10, r4
	sub	r11, r11, r5
	sub	r12, r12, r6
@ Twice a Q12 distance times Q14, over 2^16: half a Q12 one.
	ldr	r4, [r0, #BOX_AXIS + 0]
	ldr	r5, [r0, #BOX_AXIS + 4]
	smulwb	r6, r7, r4
	smlawt	r6, r8, r4, r6
	smlawb	r6, r9, r5, r6
	smulwb	lr, r10, r4
	smlawt	lr, r11, r4, lr
	smlawb	lr, r12, r5, lr
	ldr	r4, [r0, #BOX_FACE + 0]
	add	r4, r4, r3, lsr #5
	cmp	r6, r4
	cmpgt	lr, r4
	bgt	.Lmissed
	cmn	r6, r4
	cmnlt	lr, r4
	blt	.Lmissed
	ldr	r4, [r0, #BOX_AXIS + 8]
	smulwt	r6, r7, r5
	smlawb	r6, r8, r4, r6
	smlawt	r6, r9, r4, r6
	smulwt	lr, r10, r5
	smlawb	lr, r11, r4, lr
	smlawt	lr, r12, r4, lr
	ldr	r4, [r0, #BOX_FACE + 4]
	add	r4, r4, r3, lsr #5
	cmp	r6, r4
	cmpgt	lr, r4
	bgt	.Lmissed
	cmn	r6, r4
	cmnlt	lr, r4
	blt	.Lmissed
	ldr	r4, [r0, #BOX_AXIS + 12]
	ldr	r5, [r0, #BOX_AXIS + 16]
	smulwb	r6, r7, r4
	smlawt	r6, r8, r4, r6
	smlawb	r6, r9, r5, r6
	smulwb	lr, r10, r4
	smlawt	lr, r11, r4, lr
	smlawb	lr, r12, r5, lr
	ldr	r4, [r0, #BOX_FACE + 8]
	add	r4, r4, r3, lsr #5
	cmp	r6, r4
	cmpgt	lr, r4
	bgt	.Lmissed
	cmn	r6, r4
	cmnlt	lr, r4
	bge	.Lpassed
.Lmissed:
	ldr	lr, [sp, #48]
	orr	lr, lr, r2
	str	lr, [sp, #48]
.Lpassed:
	mov	r2, r2, lsl #1
	add	r0, r0, #BOX_SIZE
	cmp	r1, #0
	bne	.Lnext
	ldr	r0, [sp, #48]
	add	sp, sp, #52
	pop	{r4-r11, pc}
	.size	ndsHbBoxesMissed, .-ndsHbBoxesMissed
