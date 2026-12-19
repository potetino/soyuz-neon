#ifndef DN_MOUSE_H
#define DN_MOUSE_H

#include "neon.h"
#include "panel.h"
#include "system_tools.h"

typedef struct {
    i8 x, y;
    u8 buttons;
} MousePacket;

/* Keep the MSX packet and buttons unchanged. Widen before scaling motion. */
static inline i16 mouse_delta(i8 value)
{
    return system_mouse == 2 ? (i16)value * 2 : (i16)value;
}

static inline u8 mouse_nibble(u16 delay)
{
    __asm__ volatile ("1: sob %0,1b" : "+r"(delay) :: "cc");
    return (u8)MMIO16(PPI_C) >> 4;
}

static inline u8 mouse_read(MousePacket *p)
{
    /* MSX mouse on PA7 and PC7:4. Preserve the RTC gate in PC0. */
    u16 pa = ((u8)MMIO16(PPI_A) | 0140) & ~0200;
    MMIO16(PPI_A) = pa | 0200;
    u8 x = mouse_nibble(48) << 4;
    MMIO16(PPI_A) = pa;
    x |= mouse_nibble(8);
    MMIO16(PPI_A) = pa | 0200;
    u8 y = mouse_nibble(8) << 4;
    MMIO16(PPI_A) = pa;
    y |= mouse_nibble(8);
    p->x = x;
    p->y = y;
    p->buttons = ~MMIO16(PPI_A) & 0140;
    u8 valid = x != 255 || y != 255 || p->buttons;
    if (valid)
        panel.mouse = 1;
    return valid;
}
#endif
