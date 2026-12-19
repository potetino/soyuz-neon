        .text
        .globl _text_changed, _text_scan, _text_copy_row, _strip_commit

/* A row in history may start at an odd address. */
_text_copy_row:
        mov     2(sp),r0
        mov     4(sp),r1
        mov     r2,-(sp)
        mov     $10,r2
4:      .rept   6
        movb    (r1)+,(r0)+
        .endr
        sob     r2,4b
        movb    (r1)+,(r0)+
        movb    (r1),(r0)
        mov     (sp)+,r2
        rts     pc

/* Switch a shared eight-scan input/status band with a short burst. */
_strip_commit:
        mov     2(sp),r0
        mov     4(sp),r1
        .rept   16
        mov     (r1)+,(r0)+
        .endr
        rts     pc

/* Logical cells and cached runs are both word-aligned. */
_text_changed:
        mov     r2,-(sp)
        mov     4(sp),r0
        mov     6(sp),r1
        mov     $31,r2
1:      cmp     (r0)+,(r1)+
        bne     2f
        sob     r2,1b
2:      mov     r2,r0
        mov     (sp)+,r2
        rts     pc

/* VM1 scan, 62 glyphs at x=26. The glyphs table holds pointers to
   successive scan bytes, advanced in place. All shapes are six bits. */
_text_scan:
        mov     2(sp),r0
        mov     4(sp),r1
        mov     r2,-(sp)
        mov     r3,-(sp)
        mov     r4,-(sp)
        movb    @(r1),r2
        inc     (r1)+
        asl     r2
        asl     r2
        movb    r2,(r0)+
        mov     $15,r4
3:      movb    @(r1),r2
        inc     (r1)+
        movb    @(r1),r3
        inc     (r1)+
        ash     $6,r3
        bis     r3,r2
        movb    r2,(r0)+
        swab    r3
        movb    @(r1),r2
        inc     (r1)+
        ash     $4,r2
        bisb    r2,r3
        movb    r3,(r0)+
        swab    r2
        movb    @(r1),r3
        inc     (r1)+
        asl     r3
        asl     r3
        bis     r3,r2
        movb    r2,(r0)+
        sob     r4,3b
        movb    @(r1),(r0)
        inc     (r1)
        mov     (sp)+,r4
        mov     (sp)+,r3
        mov     (sp)+,r2
        rts     pc
