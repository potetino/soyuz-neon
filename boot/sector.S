#include "neon.h"

	.text
	.globl _start, _boot_failed
_start:
	br	start
#ifdef UNIVERSAL_FD0
	.ascii "UFD1"
expected_sum:
	.word 0
#else
sector_count:
	.word	0
expected_sum:
	.word	0
first_lba:
	.word	KERNEL_LBA
#endif

start:
	mtps	$0340
	mov	$VIDEO_4K_PAGES,*$ROM_GET4K
	nop
	mov	$ARENA_PAGES,r3
video_select:
	bcs	video_fallback
	mov	r0,video
	br	memory_map
video_fallback:
	add	$VIDEO_PAGES,r3
memory_map:
	mov	$BOOT_MAPBUF,*$ROM_GETSMAP
	nop
	mov	r3,r1
	tst	r0
	beq	reserve
	cmp	r0,$ROM_MAP_MAX
	bhi	reserve
	mov	r0,map_size
	ash	$2,r0
	cmp	r0,r1
	blos	reserve
	mov	r0,r1
reserve:
	mov	r1,*$ROM_GET8K
	nop
	bcc	allocated
	dec	r1
	cmp	r1,r3
	bhis	reserve
	jmp	bad_arena
allocated:
	mov	r0,arena
	cmp	r3,$ARENA_PAGES
	beq	have_video
	add	$ARENA_VIDEO_FALLBACK,r0
	mov	r0,video
have_video:
	/* Return the high end of the reservation to the firmware. */
	mov	r1,r0
	sub	$ROM_RESERVE,r0
	cmp	r0,r3
	blo	keep_all
	mov	r0,r1
	ash	$5,r0
	add	arena,r0
	mov	$ROM_RESERVE,*$ROM_FREMEM
	nop
keep_all:
	mov	r1,pages
	mov	$0377,*$PIC_MASK
#ifdef UNIVERSAL_FD0
	/* Read the CF descriptor into the future first kernel sector.
	   No instructions from the descriptor are executed. */
	mov	arena,r2
	mov	r2,*$UR2
	mov	$BOOT_WINDOW+ENTRY,r1
	mov	$KERNEL_LBA-1,r5
	jsr	pc,read_sector
	bcs	bad_disk
	mov	$BOOT_WINDOW+ENTRY,r1
	cmp	(r1),$0403
	bne	bad_size
	cmp	6(r1),$KERNEL_LBA
	bne	bad_size
	inc	r5
	mov	4(r1),expected_sum
	mov	2(r1),r3
#else
	mov	sector_count,r3
#endif
	beq	bad_size
	cmp	r3,$KERNEL_MAX_SECTORS
	bhi	bad_size
#ifndef UNIVERSAL_FD0
	cmp	first_lba,$KERNEL_LBA
	bne	bad_size
	mov	first_lba,r5
	mov	arena,r2
	mov	r2,*$UR2
	mov	$BOOT_WINDOW+ENTRY,r1
#endif
	clr	r4
next:
	jsr	pc,read_sector
	bcs	bad_disk
	inc	r5
	cmp	r1,$BOOT_WINDOW+020000
	bne	advance
	add	$WINDOW_STEP,r2
	mov	r2,*$UR2
	mov	$BOOT_WINDOW,r1
advance:
	sob	r3,next
	cmp	r4,expected_sum
	bne	bad_sum

	mov	arena,r3
	mov	r3,r0
	add	$ARENA_LEX,r0
	mov	r0,*$UR6
	mov	$trampoline,r0
	mov	$APERTURE,r1
	mov	$trampoline_words,r2
copy:
	mov	(r0)+,(r1)+
	sob	r2,copy
	mov	map_size,r2
#ifdef DISK_SERVICE
	bis	$0100000,r2
#endif
	mov	video,r4
	mov	pages,r5
	jmp	*$APERTURE

bad_size:
	mov	$1,r3
	br	show_failure
bad_disk:
	mov	$2,r3
	br	show_failure
bad_sum:
	mov	$3,r3
	br	show_failure
bad_arena:
	mov	$4,r3
show_failure:
	mov	r3,r0
	add	$060,r0
	movb	r0,msg_number
	mov	$msg,r1
print_failure:
	movb	(r1)+,r0
	beq	end_failure
	mov	r0,*$ROM_DBUF
	br	print_failure
end_failure:
	mov	r3,r0
_boot_failed:
	br	_boot_failed

/* r5 = 16-bit LBA, r1 = destination, r4 = running checksum. */
read_sector:
	mov	$0177777,r0
wait_idle:
	bitb	$ATA_BUSY,*$IDE_STATUS
	beq	issue
	sob	r0,wait_idle
	br	io_error
issue:
	bitb	$ATA_READY,*$IDE_STATUS
	beq	io_error
	cmpb	*$IDE_STATUS,$(IDE_STATUS & 0377)
	bne	have_card
	cmpb	*$IDE_COUNT,$(IDE_COUNT & 0377)
	beq	io_error
have_card:
	movb	$ATA_LBA,*$IDE_HEAD
	movb	$1,*$IDE_COUNT
	movb	r5,*$IDE_LBA0
	mov	r5,r0
	swab	r0
	movb	r0,*$IDE_LBA1
	clrb	*$IDE_LBA2
	movb	$ATA_READ,*$IDE_STATUS
	mov	$0177777,r0
wait_data:
	bitb	$ATA_BUSY,*$IDE_STATUS
	bne	poll
	bitb	$ATA_ERR+ATA_FAULT,*$IDE_STATUS
	bne	io_error
	bitb	$ATA_DRQ,*$IDE_STATUS
	bne	transfer
poll:
	sob	r0,wait_data
io_error:
	sec
	rts	pc
transfer:
	mov	$256,r0
read_word:
	mov	*$IDE_DATA,(r1)
	add	(r1)+,r4
	sob	r0,read_word
	clc
	rts	pc

/* The code executing the bank switch is never in UR0–UR5. */
trampoline:
	mov	$UR0,r0
	mov	r3,r1
map:
	mov	r1,(r0)+
	add	$WINDOW_STEP,r1
	cmp	r0,$UR6
	blo	map
	jmp	*$ENTRY
trampoline_end:
trampoline_words = (trampoline_end - trampoline) >> 1

arena:	.word	0
video:	.word	0
pages:	.word	0
map_size:	.word	0
msg:	.ascii "\r\nBOOT E"
msg_number:
	.asciz "0\r\n"
	.even
