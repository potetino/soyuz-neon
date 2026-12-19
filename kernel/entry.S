#include "neon.h"

	.globl __stack_floor, __stack_top
	.globl __stack_guard, __stack_rescue
	__stack_guard = STACK_GUARD
	__stack_rescue = STACK_RESCUE
	__stack_floor = STACK_FLOOR
	__stack_top = STACK_TOP

	.text
	.globl _start, _boot_probe, _trap_count, _fault_pc, _kernel_syscall
_start:
	mtps	$0340
	mov	$STACK_TOP,sp
	mov	$_bss_begin,r0
clear_bss:
	cmp	r0,$_bss_end
	bhis	stack_guard
	clr	(r0)+
	br	clear_bss
stack_guard:
	mov	$STACK_TOP,_stack_min
	mov	$STACK_RESCUE,r0
fill_stack:
	mov	$STACK_MARK,(r0)+
	cmp	r0,$STACK_TOP
	blo	fill_stack

	clr	r0
vectors:
	mov	$unexpected,(r0)+
	mov	$0340,(r0)+
	cmp	r0,$ENTRY
	blo	vectors
	mov	$bad_bus,*$004
	mov	$reserved_fault,*$010
	mov	$breakpoint,*$014
	mov	$power_fault,*$024
	mov	$system_call,*$034
	mov	r3,_arena_bank
	mov	r4,_video_bank
	mov	r2,_rom_map_bytes
	mov	r5,_arena_pages
	bpt
	jsr	pc,_kernel_main

unexpected:
	mov	$0177777,_fault_vector
	br	panic_entry
reserved_fault:
	mov	$010,_fault_vector
	br	panic_entry
power_fault:
	mov	$024,_fault_vector
panic_entry:
#ifndef DN_BANK_PROBE
	tst	_native_context
	beq	kernel_fault
	jmp	_native_fault_exit
kernel_fault:
#endif
	tst	_fault_active
	bne	panic_stop
	inc	_fault_active
	mov	(sp),_fault_pc
	mov	2(sp),_fault_psw
	mov	sp,_fault_sp
	mov	$STACK_TOP,sp
	jmp	_kernel_panic
panic_stop:
	br	panic_stop

breakpoint:
	inc	_trap_count
	rti

bad_bus:
	mov	$004,_fault_vector
	br	panic_entry

/* TRAP 0: u16 operation, mailbox address, mailbox byte size. */
system_call:
#ifndef DN_BANK_PROBE
	tst	_native_context
	beq	kernel_trap
	jmp	_native_trap_exit
kernel_trap:
	jsr	pc,_stack_check
#endif
	mov	r1,-(sp)
	mov	r2,-(sp)
	mov	r2,-(sp)
	mov	r1,-(sp)
	mov	r0,-(sp)
	jsr	pc,_dn_trap
	jsr	pc,_stack_check
	add	$6,sp
	mov	(sp)+,r2
	mov	(sp)+,r1
	rti

_kernel_syscall:
	mov	r2,-(sp)
	mov	4(sp),r0
	mov	6(sp),r1
	mov	8(sp),r2
	trap	$0
	mov	(sp)+,r2
	rts	pc

/* Fast check preserves registers, including the TRAP return value in r0.
   A full scan (C ABI, clobbers r0) runs on ticks and before disk writes. */
	.globl _stack_check, _stack_scan, _stack_min, _current_module
_stack_scan:
	mov	$STACK_GUARD,r0
1:	cmp	(r0)+,$STACK_MARK
	bne	stack_broken
	cmp	r0,$STACK_FLOOR
	blo	1b
_stack_check:
	cmp	sp,$STACK_FLOOR
	blo	stack_broken
	cmp	sp,$STACK_TOP
	bhis	stack_broken
	cmp	sp,_stack_min
	bhis	2f
	mov	sp,_stack_min
2:	cmp	*$STACK_LAST,$STACK_MARK
	bne	stack_broken
	rts	pc

/* No pushes or C calls on the suspect stack. If SP is invalid, report
   our detection PC instead of dereferencing an untrusted return address. */
stack_broken:
	mov	sp,_fault_sp
	mov	$stack_broken,_fault_pc
	cmp	sp,$STACK_FLOOR
	blo	3f
	cmp	sp,$STACK_TOP
	bhis	3f
	mov	(sp),_fault_pc
3:	mov	$STACK_GUARD,sp
	mov	$0177776,_fault_vector
	inc	_fault_active
#ifdef DN_BANK_PROBE
	jmp	_kernel_panic
#else
	jmp	_stack_fault
#endif
	.bss
	.even
_stack_min:	.space	2
_current_module: .space	2
	.globl _arena_bank, _arena_pages, _video_bank, _rom_map_bytes, _fault_vector, _fault_psw, _fault_sp
_arena_bank:	.space	2
_arena_pages:	.space	2
_video_bank:	.space	2
_rom_map_bytes:	.space	2
_fault_vector:	.space	2
_fault_psw:	.space	2
_fault_sp:	.space	2
_fault_active:	.space	2
_trap_count:	.space	2
_fault_pc:	.space	2
_boot_probe:	.space	2
