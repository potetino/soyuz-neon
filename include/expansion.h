#ifndef DN_EXPANSION_H
#define DN_EXPANSION_H

#include "neon.h"

#define A2_SIGNATURE 0x4132
#define A2_FIRST_SLOT 0161300
#define SHARED_SLOT 0161500
#define ARGON_PORT(n) MMIO8(SHARED_SLOT + 2 * (n))

static inline u16 a2_card_base(void)
{
    if (MMIO16(A2_FIRST_SLOT) == A2_SIGNATURE)
        return A2_FIRST_SLOT;
    return MMIO16(SHARED_SLOT) == A2_SIGNATURE ? SHARED_SLOT : 0;
}

static inline u8 argon_detected(void)
{
    return MMIO16(SHARED_SLOT) != A2_SIGNATURE && ARGON_PORT(8) == 0131;
}

#endif
