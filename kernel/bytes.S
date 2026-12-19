/* PDP-11 C ABI. Byte accesses also handle odd addresses and exact tails.
   Test length before SOB: zero would mean 65536 iterations. */
        .text
        .globl _memcpy, _memset, _crc16
_memcpy:
        mov r2,-(sp)
        mov 4(sp),r0
        mov 6(sp),r1
        mov 010(sp),r2
        beq 2f
1:      movb (r1)+,(r0)+
        sob r2,1b
2:      mov 4(sp),r0
        mov (sp)+,r2
        rts pc

_memset:
        mov r2,-(sp)
        mov 4(sp),r0
        mov 6(sp),r1
        mov 010(sp),r2
        beq 2f
1:      movb r1,(r0)+
        sob r2,1b
2:      mov 4(sp),r0
        mov (sp)+,r2
        rts pc

/* CRC-CCITT, same table and seed as DNFS. Swap puts the old high
   byte in the low half for indexing; CLRB leaves (crc << 8). */
_crc16:
        mov r2,-(sp)
        mov r3,-(sp)
        mov 6(sp),r0
        mov 010(sp),r1
        mov 012(sp),r2
        beq 2f
1:      swab r0
        movb (r1)+,r3
        xor r0,r3
        bic $0177400,r3
        asl r3
        mov _byte_crc(r3),r3
        clrb r0
        xor r3,r0
        sob r2,1b
2:      mov (sp)+,r3
        mov (sp)+,r2
        rts pc
