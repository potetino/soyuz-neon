#include "banks.h"
#include "core.h"
#include "status.h"

#define OWNER_A 2
#define OWNER_B 3
#define SAMPLE_SIZE 160
#define SENTINEL ((volatile u16 *)APERTURE)

volatile u16 bank_probe_step, bank_probe_done;
const u16 bank_bytes_v2=25;
extern volatile u16 trap_count;
static u8 sample[SAMPLE_SIZE], actual[SAMPLE_SIZE];

static void check(u16 step, u8 ok)
{
    bank_probe_step = step;
    if (!ok)
        for (;;) { }
}

u16 dn_trap(u16 operation, void *mailbox, u16 length)
{
    (void)operation;
    (void)mailbox;
    (void)length;
    return DN_UNSUPPORTED;
}

void kernel_panic(void)
{
    for (;;) { }
}

static void sentinels(const BankRef *ref, u16 pages, u8 write)
{
    for (u16 i = 0; i < pages; ++i) {
        u16 saved;
        check(13, bank_map(OWNER_B, ref, i, &saved) == DN_OK);
        u16 expected = 0xa000 | i;
        if (write)
            *SENTINEL = expected;
        else
            check(14, *SENTINEL == expected);
        bank_restore(saved);
    }
}

void kernel_main(void)
{
    BankRef large, adjacent, tail, replacement;
    banks_init();
    u16 initial = bank_available();
    u16 before = MMIO16(UR6);
    check(1, initial >= 12 && bank_claim(OWNER_A, 9, &large) == DN_OK &&
             bank_claim(OWNER_A, 2, &adjacent) == DN_OK && bank_available() == initial - 11);

    u16 outer, inner;
    check(2, bank_map(OWNER_A, &large, 8, &outer) == DN_OK && outer == before);
    *SENTINEL = 034567;
    u16 mapped = MMIO16(UR6);
    check(3, bank_map(OWNER_A, &adjacent, 0, &inner) == DN_OK && inner == mapped);
    *SENTINEL = 076543;
    __asm__ volatile ("bpt" ::: "memory");
    check(4, trap_count == 2 && *SENTINEL == 076543);
    bank_restore(inner);
    check(5, MMIO16(UR6) == mapped && *SENTINEL == 034567);
    bank_restore(outer);

    for (u16 i = 0; i < sizeof(sample); ++i)
        sample[i] = i ^ 0xd3;
    check(6, bank_write(OWNER_A, &large, BANK_BYTES - 3, sample, sizeof(sample)) == DN_OK &&
             bank_read(OWNER_A, &large, BANK_BYTES - 3, actual, sizeof(actual)) == DN_OK &&
             !memcmp(sample, actual, sizeof(actual)));
    check(7, bank_write(OWNER_A, &large, 65536UL - 3, sample, sizeof(sample)) == DN_OK &&
             bank_read(OWNER_A, &large, 65536UL - 3, actual, sizeof(actual)) == DN_OK &&
             !memcmp(sample, actual, sizeof(actual)));
    check(8, bank_copy(OWNER_A, &adjacent, BANK_BYTES - 2, &large, 65536UL - 3, sizeof(sample)) == DN_OK &&
             bank_read(OWNER_A, &adjacent, BANK_BYTES - 2, actual, sizeof(actual)) == DN_OK &&
             !memcmp(sample, actual, sizeof(actual)));
    check(9, bank_copy(OWNER_A, &large, 65536UL + 6, &large, 65536UL - 3, sizeof(sample)) == DN_OK &&
             bank_read(OWNER_A, &large, 65536UL + 6, actual, sizeof(actual)) == DN_OK &&
             !memcmp(sample, actual, sizeof(actual)));
    check(10, bank_copy(OWNER_A, &large, 65536UL - 3, &large, 65536UL + 6, sizeof(sample)) == DN_OK &&
              bank_read(OWNER_A, &large, 65536UL - 3, actual, sizeof(actual)) == DN_OK &&
              !memcmp(sample, actual, sizeof(actual)));
    check(11, bank_read(OWNER_A, &large, 9UL * BANK_BYTES - 1, actual, 2) == DN_INVALID &&
              bank_read(OWNER_A, &large, 9UL * BANK_BYTES, actual, 0) == DN_OK &&
              bank_write(OWNER_A, &large, 0xffffffffUL, sample, 1) == DN_INVALID &&
              bank_map(OWNER_A, &large, 9, &inner) == DN_INVALID &&
              bank_read(OWNER_B, &large, 0, actual, 1) == DN_INVALID &&
              bank_release(OWNER_B, &large) == DN_INVALID && MMIO16(UR6) == before);

    u16 remaining = bank_available();
    check(12, bank_claim(OWNER_B, remaining, &tail) == DN_OK && !bank_available() &&
              bank_claim(OWNER_A, 1, &replacement) == DN_FULL);
    sentinels(&tail, remaining, 1);
    sentinels(&tail, remaining, 0);
    check(15, bank_read(OWNER_A, &large, 65536UL - 3, actual, sizeof(actual)) == DN_OK &&
              !memcmp(sample, actual, sizeof(actual)) &&
              bank_read(OWNER_A, &adjacent, BANK_BYTES - 2, actual, sizeof(actual)) == DN_OK &&
              !memcmp(sample, actual, sizeof(actual)));
    check(16, bank_release(OWNER_A, &large) == DN_OK &&
              bank_claim(OWNER_A, 9, &replacement) == DN_OK &&
              replacement.slot == large.slot && replacement.serial != large.serial &&
              bank_release(OWNER_A, &large) == DN_INVALID &&
              bank_read(OWNER_A, &large, 0, actual, 1) == DN_INVALID);
    check(17, bank_release(OWNER_A, &adjacent) == DN_OK &&
              bank_release(OWNER_A, &replacement) == DN_OK &&
              bank_release(OWNER_B, &tail) == DN_OK && bank_available() == initial);

    BankRef held[LEASE_COUNT];
    /* With 512 KiB the guest runs out of pages before lease slots. */
    u16 count = initial < LEASE_COUNT ? initial : LEASE_COUNT;
    for (u16 i = 0; i < count; ++i)
        check(18, bank_claim(OWNER_A, 1, &held[i]) == DN_OK);
    check(19, bank_available() == initial - count &&
              bank_claim(OWNER_B, 1, &replacement) == DN_FULL);
    for (u16 i = 0; i < count; ++i)
        check(20, bank_release(OWNER_A, &held[i]) == DN_OK);
    check(21, bank_available() == initial && MMIO16(UR6) == before);
    /* Byte loops must preserve the ABI, including zero-sized and
       odd, unaligned slices. CRC vector is CRC-16/CCITT-FALSE. */
    check(22, memset(actual,0x1a5,160)==actual &&
              memset(actual+1,0,0)==actual+1 &&
              memcpy(actual+1,sample,0)==actual+1 && actual[1]==0xa5);
    check(23, memcpy(actual+1,sample+3,155)==actual+1 &&
              actual[0]==0xa5 && actual[156]==0xa5 &&
              !memcmp(actual+1,sample+3,155));
    check(24, crc16(0x7321,actual,0)==0x7321 &&
              crc16(0xffff,"123456789",9)==0x29b1 &&
              crc16(crc16(0xffff,"1234",4),"56789",5)==0x29b1);
    for (u16 i=0;i<160;i++) sample[i]=(u8)(i+96);
    check(25,crc16(0xffff,sample,160)==0xcdd);
    bank_probe_done = 0x6d4d;
    for (;;) { }
}
