#include "native.h"

	.text
	.globl _app_main
_app_main:
	mov	$NATIVE_MEMINFO,r0
	trap	$0
	tst	r0
	bne	failed
	mov	r2,-(sp)
	mov	r1,r0
	mov	$ram,r1
	jsr	pc,decimal
	mov	(sp)+,r0
	mov	$free,r1
	jsr	pc,decimal
	mov	$NATIVE_PUT,r0
	mov	$line,r1
	mov	$line_end-line,r2
	trap	$0
	tst	r0
	bne	failed
	mov	$NATIVE_SLEEP,r0
	mov	$3,r1
	trap	$0
	clr	r1
	br	exit
failed:
	mov	$1,r1
exit:
	mov	$NATIVE_EXIT,r0
	trap	$0

/* r0 is an unsigned count up to 512, r1 points to three digits. */
decimal:
	mov	$060,r2
hundreds:
	cmp	r0,$100
	blo	hundreds_done
	sub	$100,r0
	inc	r2
	br	hundreds
hundreds_done:
	movb	r2,(r1)+
	mov	$060,r2
tens:
	cmp	r0,$10
	blo	tens_done
	sub	$10,r0
	inc	r2
	br	tens
tens_done:
	movb	r2,(r1)+
	add	$060,r0
	movb	r0,(r1)
	rts	pc

	.data
line:	.ascii "RAM "
ram:	.ascii "000"
	.ascii " BANKS, FREE "
free:	.ascii "000\n"
line_end:
	.even
