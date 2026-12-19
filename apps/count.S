#include "native.h"

	.text
	.globl _app_main
_app_main:
	mov	$012345,r3
	mov	$023456,r4
	mov	$034567,r5
	mov	$045670,-(sp)
next:
	cmp	r3,$012345
	bne	failed
	cmp	r4,$023456
	bne	failed
	cmp	r5,$034567
	bne	failed
	cmp	(sp),$045670
	bne	failed
	inc	counter
	mov	counter,r1
	add	$060,r1
	movb	r1,digit
	mov	$NATIVE_PUT,r0
	mov	$line,r1
	mov	$line_end-line,r2
	trap	$0
	tst	r0
	bne	failed
	cmp	counter,$3
	beq	finish
	mov	$NATIVE_SLEEP,r0
	mov	$3,r1
	trap	$0
	br	next
finish:
	tst	(sp)+
	clr	r1
	br	exit
failed:
	mov	$1,r1
exit:
	mov	$NATIVE_EXIT,r0
	trap	$0

	.data
line:	.ascii "COUNT "
digit:	.ascii "0\n"
line_end:
	.even
	.bss
	.even
counter: .space 2
