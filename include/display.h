#ifndef DN_DISPLAY_H
#define DN_DISPLAY_H

#include "neon.h"

#define RASTER_STRIDE 52
#define RASTER_ROWS 300
#define RASTER_PAGE_ROWS (BANK_BYTES / RASTER_STRIDE)
/* Console tables must survive help over a BMP or slide.
   Two field tables and the alternate line descriptors share the final
   4 KiB of video RAM. Both roots have the same high word even with a
   4 KiB-aligned ROM allocation. Offsets for graphics_table are from page 2. */
#define FIELD_BYTES (313 * 4)
#define CONSOLE_TAS (2 * BANK_BYTES + 4096)
#define SECOND_TAO (4096 + 2 * FIELD_BYTES)
#define CONSOLE_TAO 03400
#define GRAPHICS_TAS 05700
#define GRAPHICS_TAO 010300
_Static_assert(SECOND_TAO + (RASTER_ROWS + 1) * 4 <= BANK_BYTES, "Console tables");
_Static_assert(CONSOLE_TAO + (RASTER_ROWS + 1) * 4 <= GRAPHICS_TAS, "Console lines");
_Static_assert(GRAPHICS_TAS + 313 * 4 <= GRAPHICS_TAO, "Graphics field table");

#include "slide_count.h"
#define GALLERY_MUTE 100
#define GALLERY_INPUT 101
#define GALLERY_TEST 102
_Static_assert(LESSON_SLIDES < GALLERY_MUTE && TOUR_SLIDES < GALLERY_MUTE, "Gallery commands");

static inline u16 raster_color(u8 r, u8 g, u8 b)
{
    return ((r & 0xe0) << 5) | (r & 0x18) | ((g & 0xe0) << 8) |
           ((g & 0x1c) << 3) | ((b & 0xc0) << 2) | ((b >> 3) & 7);
}

extern u8 graphics_active;
void graphics_write(u16 page, u16 offset, const void *bytes, u16 length);
void graphics_table(u16 tas);
void graphics_restore(void);
#endif
