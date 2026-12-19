/* Freestanding GCC bridge. r0/r1 are volatile, r2-r5 belong to the caller. */
        .text
        .globl _app_main, ___main
_app_main:
        jsr pc,_main
        mov r0,r1
        mov $21,r0
        trap $0
___main:
        rts pc

        .globl _neon_print
_neon_print:
        mov r2,-(sp)
        mov 4(sp),r1
        mov r1,r2
1:      tstb (r2)+
        bne 1b
        sub r1,r2
        dec r2
        mov $19,r0
        trap $0
        mov (sp)+,r2
        rts pc

        .macro one name,number
        .globl _neon_\name
_neon_\name:
        mov 2(sp),r1
        mov $\number,r0
        trap $0
        rts pc
        .endm
        one number,28
        one sleep,22
        one note,30
        one bar,31

        .globl _neon_yield
_neon_yield:
        mov $20,r0
        trap $0
        rts pc

        .macro query name,number,reg,convert=0
        .globl _neon_\name
_neon_\name:
        mov r2,-(sp)
        mov r3,-(sp)
        mov $\number,r0
        trap $0
        mov \reg,r0
        .if \convert
        asl r0
        asl r0
        asl r0
        .endif
        mov (sp)+,r3
        mov (sp)+,r2
        rts pc
        .endm
        query version,1,r1
        query tasks,1,r3
        query ram,2,r1,1
        query free,2,r2,1
        query slots,25,r2
        query ticks,29,r1

        /* Native calls 32..75 return a signed result in R1.
           Save the non-volatile registers before loading up to five words. */
        .macro sdk name,number,argc
        .globl _neon_\name
_neon_\name:
        mov r2,-(sp)
        mov r3,-(sp)
        mov r4,-(sp)
        mov r5,-(sp)
        .if \argc>0
        mov 10(sp),r1
        .endif
        .if \argc>1
        mov 12(sp),r2
        .endif
        .if \argc>2
        mov 14(sp),r3
        .endif
        .if \argc>3
        mov 16(sp),r4
        .endif
        .if \argc>4
        mov 18(sp),r5
        .endif
        mov $\number,r0
        trap $0
        mov r1,r0
        mov (sp)+,r5
        mov (sp)+,r4
        mov (sp)+,r3
        mov (sp)+,r2
        rts pc
        .endm
#define NEON_CALL(name,number,argc,string) sdk name,number,argc
#ifdef NEON_LINK_USED
#include <used_calls.h>
#else
#include "calls.h"
#endif
