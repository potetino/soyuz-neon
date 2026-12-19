#ifndef DN_BANKS_H
#define DN_BANKS_H

#include "neon.h"

#define WORK_BANK        (arena_bank + ARENA_WORK)
#define WORK_EDITOR      (APERTURE + 01000)
#define WORK_STORE       (APERTURE + 03000)
#define WORK_DNAP        (APERTURE + 04000)
#define WORK_SELF        (APERTURE + 05000)
#define WORK_UPDATE      (APERTURE + 06000)
#define WORK_PAYLOAD     (APERTURE + 07000)
#define WORK_DRAFT       (APERTURE + 010000)
#define WORK_CF_TAGS     (WORK_DRAFT + 512)
typedef struct {
    u16 owner, serial, first, pages;
} Lease;

#define MODULE_OWNER 2
#define DICT_OWNER 31
#define COLOR_OWNER 7
#define EDITOR_OWNER 32
#define SURFACE_OWNER 35
#define IMAGE_OWNER 6
#define GALLERY_OWNER 4
void bank_snapshot(Lease *out);

#define BANK_DIAGNOSTICS 1
#define LEASE_COUNT 48

typedef struct {
    u16 slot, serial;
} BankRef;

static inline void bank_select(u16 bank)
{
    /* Ordinary pointers in the aperture refer to different memory after this write. */
    __asm__ volatile ("" ::: "memory");
    MMIO16(UR6) = bank;
    __asm__ volatile ("" ::: "memory");
}

static inline u16 bank_window(u16 bank)
{
    u16 previous = MMIO16(UR6);
    bank_select(bank);
    return previous;
}

static inline void bank_restore(u16 previous)
{
    bank_select(previous);
}

typedef struct { u16 offset, expected, actual; } RamFault;
u16 bank_test_free(u16 page, u16 pass, RamFault *fault);
void banks_init(void);
u16 bank_available(void);
u16 bank_claim(u16 owner, u16 pages, BankRef *out);
u16 bank_release(u16 owner, const BankRef *ref);
u16 bank_map(u16 owner, const BankRef *ref, u16 page, u16 *previous);
u16 bank_base(u16 owner, const BankRef *ref);
u16 bank_read(u16 owner, const BankRef *ref, u32 offset, void *out, u16 bytes);
u16 bank_write(u16 owner, const BankRef *ref, u32 offset, const void *in, u16 bytes);
u16 bank_copy(u16 owner, const BankRef *dst, u32 to,
              const BankRef *src, u32 from, u16 bytes);

#endif
