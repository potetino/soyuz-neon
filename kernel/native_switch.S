#include "neon.h"
#include "native.h"

	.text
	.globl _native_resume, _native_trap_exit, _native_fault_exit, _native_context

/* Assembly executes only in the fixed kernel windows. */
_native_resume:
	mov	r2,-(sp)
	mov	r3,-(sp)
	mov	r4,-(sp)
	mov	r5,-(sp)
	mov	10(sp),r0
	mov	r0,_native_context
	mov	sp,kernel_sp
	mov	12(sp),kernel_ur6
	clr	stop_reason
	mov	NC_SP(r0),sp
	mov	NC_PSW(r0),-(sp)
	mov	NC_PC(r0),-(sp)
	mov	2(r0),r1
	mov	4(r0),r2
	mov	6(r0),r3
	mov	8(r0),r4
	mov	10(r0),r5
	mov	(r0),r0
	rti

_native_fault_exit:
	mov	_fault_vector,stop_reason
_native_trap_exit:
	mov	r0,saved_r0
	mov	_native_context,r0
	mov	saved_r0,(r0)
	mov	r1,2(r0)
	mov	r2,4(r0)
	mov	r3,6(r0)
	mov	r4,8(r0)
	mov	r5,10(r0)
	mov	(sp)+,NC_PC(r0)
	mov	(sp)+,NC_PSW(r0)
	mov	sp,NC_SP(r0)
	mov	*$UR6,NC_UR6(r0)
	mov	kernel_sp,sp
	mov	kernel_ur6,*$UR6
	clr	_native_context
	jsr	pc,_stack_check
	mov	(sp)+,r5
	mov	(sp)+,r4
	mov	(sp)+,r3
	mov	(sp)+,r2
	mov	stop_reason,r0
	rts	pc

	.bss
	.even
_native_context: .space 2
kernel_sp: .space 2
kernel_ur6: .space 2
stop_reason: .space 2
saved_r0: .space 2
