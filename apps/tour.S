#include "native.h"
#include "tour_text.h"
#include "slide_count.h"
#ifdef LESSON
	.set last_page,LESSON_SLIDES
#else
	.set last_page,TOUR_SLIDES
#endif

	.macro say label
	mov	$NATIVE_PUT,r0
	mov	$\label,r1
	mov	$\label\()_end-\label,r2
	trap	$0
	.endm

	.text
	.globl _app_main
_app_main:
	mov	$1,scene
	jsr	pc,draw
advance:
	mov	$NATIVE_SLEEP,r0
	mov	$1,r1
	trap	$0
	tst	cue
	beq	read_key
	clr	cue
	mov	$NATIVE_MUTE,r0
	trap	$0
read_key:
	mov	$NATIVE_KEY,r0
	trap	$0
	cmp	r1,$066
	beq	exit
	cmp	r1,$065
	beq	toggle_sound
	cmp	r1,$040
	beq	toggle_play
	cmp	r1,$1
	beq	previous
	cmp	r1,$2
	beq	following
	cmp	r1,$071
	beq	resources
	cmp	r1,$067
	beq	index
	cmp	r1,$070
	bne	page_digit
	mov	$last_page,r1
	br	picked
page_digit:
	cmp	r1,$060
	blo	automatic
	cmp	r1,$064
	bhi	automatic
index:
	sub	$060,r1
	bne	picked
	inc	r1
picked:
	mov	r1,scene
	br	manual
previous:
	cmp	scene,$1
	blos	cover
	dec	scene
	br	manual
following:
	tst	scene
	beq	cover
	cmp	scene,$last_page
	beq	advance
	inc	scene
	br	manual
cover:
	mov	$1,scene
manual:
	clr	playing
	clr	started
redraw:
	jsr	pc,draw
	br	advance
toggle_sound:
	com	sound
	br	redraw
toggle_play:
	com	playing
	beq	advance
	tst	started
	bne	advance
	com	started
	mov	$1,scene
	br	redraw
automatic:
	tst	playing
	beq	advance
	dec	seconds
	bne	advance
	cmp	scene,$last_page
	beq	exit
	inc	scene
	br	redraw
resources:
	clr	playing
	clr	started
	clr	scene
	jsr	pc,draw
	jsr	pc,statistics
	br	advance

exit:
	clr	r1
finish:
	mov	$NATIVE_EXIT,r0
	trap	$0
failed:
	mov	$1,r1
	br	finish

draw:
#ifdef LESSON
	mov	$20,seconds
#else
	mov	$7,seconds
#endif
	mov	$NATIVE_VIEW,r0
	mov	scene,r1
#ifdef LESSON
	mov	$0400,r2
	tst	sound
	beq	1f
	inc	r2
1:
#else
	mov	sound,r2
#endif
	trap	$0
	tst	r0
	bne	failed
	mov	sound,cue
	rts	pc

statistics:
	say	title
	mov	$NATIVE_MEMINFO,r0
	trap	$0
	mov	r2,-(sp)
	mov	r1,r0
	mov	$memory+TOUR_RES_FIRST,r1
	jsr	pc,number
	mov	(sp)+,r0
	mov	$memory+TOUR_RES_SECOND,r1
	jsr	pc,number
	say	memory
	mov	$NATIVE_SYSINFO,r0
	trap	$0
	mov	r3,r0
	mov	$running+TOUR_RUNNING_AT,r1
	jsr	pc,number
	say	running
	mov	$NATIVE_DISK,r0
	trap	$0
	tst	r0
	bne	stats_end
	mov	r2,-(sp)
	mov	r1,r0
	mov	$volume+TOUR_VOL_FIRST,r1
	jsr	pc,wide_number
	mov	(sp)+,r0
	mov	$volume+TOUR_VOL_SECOND,r1
	jsr	pc,number
	say	volume
stats_end:
	rts	pc

number:
	mov	r3,-(sp)
	mov	r4,-(sp)
	mov	$places,r3
place:
	mov	(r3)+,r4
	beq	number_end
	mov	$060,r2
subtract:
	cmp	r0,r4
	blo	digit
	sub	r4,r0
	inc	r2
	br	subtract
digit:
	movb	r2,(r1)+
	br	place
number_end:
	mov	(sp)+,r4
	mov	(sp)+,r3
	rts	pc

wide_number:
	mov	r4,-(sp)
	mov	$wide_places,r4
wide_place:
	mov	$060,r2
wide_subtract:
	cmp	r3,(r4)
	blo	wide_digit
	bhi	wide_increment
	cmp	r0,2(r4)
	blo	wide_digit
wide_increment:
	sub	2(r4),r0
	sbc	r3
	sub	(r4),r3
	inc	r2
	br	wide_subtract
wide_digit:
	movb	r2,(r1)+
	add	$4,r4
	cmp	r4,$wide_end
	blo	wide_place
	mov	(sp)+,r4
	rts	pc

places: .word 10000,1000,100,10,1,0
wide_places:
	.word 1525,57600,152,38528,15,16960,1,34464
	.word 0,10000,0,1000,0,100,0,10,0,1
wide_end:

	.data
title:      .byte TOUR_TITLE
title_end:
memory:     .byte TOUR_RESOURCES
memory_end:
volume:     .byte TOUR_VOLUME
volume_end:
running:    .byte TOUR_RUNNING
running_end:
	.even
	.bss
	.even
scene:   .space 2
seconds: .space 2
sound:   .space 2
cue:     .space 2
playing: .space 2
started: .space 2
