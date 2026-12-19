#include "banks.h"
#include "console.h"
#include "display.h"
#include "status.h"
#include "boot_title_art.h"

#define SPLASH_OWNER  5
#define BUFFER_COUNT  3
#define RASTER_BYTES  208
#define RASTER_WORDS  (RASTER_BYTES / 2)
#define MASK_BYTES    (RASTER_BYTES / 4)
#define FIELD_ROWS    (RASTER_ROWS + 13)
#define TITLE_TAS     010000
#define SLOGAN_TAO    (TITLE_TAS - BUFFER_COUNT * 4 * SLOGAN_ROWS)
#define SLOGAN_OFFSET (TITLE_RASTERS * RASTER_BYTES)
#define UPPER_ROWS    ((BANK_BYTES - SLOGAN_OFFSET) / RASTER_BYTES)
#define LOWER_ROWS    (SLOGAN_ROWS - UPPER_ROWS)
#define SCAN_BANDS    (RASTER_WORDS / (SCAN_WIDTH / 4))
#define TABLE_BYTES   (4 * (FIELD_ROWS + TITLE_RASTERS))
#define VM4_PALETTE   128
#define VM4_FLAGS     ((5u << 10) | (14u << 6))
#define RASTER_WINDOW (BOOT_WINDOW + BANK_BYTES)
#define FRAME_TICKS   80000UL   /* 40 ms at 2 MHz. */
#define SHOW_TICKS    14000000UL
#define WAVE_STEP     3

_Static_assert(SLOGAN_ROWS > UPPER_ROWS, "Lettering spans two bank tails");
_Static_assert(SLOGAN_OFFSET + BUFFER_COUNT * LOWER_ROWS * RASTER_BYTES <= BANK_BYTES, "Lower lettering fits");
_Static_assert(SCAN_WIDTH == 8, "Two VM4 words per step of the beam");
_Static_assert(sizeof(slogan_raster) == RASTER_BYTES * SLOGAN_ROWS, "VM4 lettering stride");
_Static_assert(CONSOLE_TAO + 4 * RASTER_ROWS <= SLOGAN_TAO, "Preserve console descriptors");
_Static_assert(TITLE_TAS + BUFFER_COUNT * TABLE_BYTES <= BANK_BYTES, "Title video tables fit");
_Static_assert(RASTER_WORDS % 4 == 0, "The blit processes four words at a time");
_Static_assert(SHOW_TICKS % FRAME_TICKS == 0, "Whole animation frames");

static void descriptor(u16 offset, u32 address, u16 flags)
{
    u16 words[] = {(u16)address, (u16)(address >> 16) | flags};
    graphics_write(2, offset, words, sizeof(words));
}

static void prepare_tables(u16 base)
{
    u32 table = ((u32)video_bank << 6) + BANK_BYTES / 2;
    for (u16 slot = 0; slot < BUFFER_COUNT; ++slot) {
        u16 caption_tao = SLOGAN_TAO + slot * SLOGAN_ROWS * 4;
        u32 upper = ((u32)(base + slot * WINDOW_STEP) << 6) + SLOGAN_OFFSET / 4;
        u32 lower = ((u32)(base + BUFFER_COUNT * WINDOW_STEP) << 6) + SLOGAN_OFFSET / 4
                  + slot * LOWER_ROWS * (RASTER_BYTES / 4);
        for (u16 row = 0; row < SLOGAN_ROWS; ++row) {
            u32 pixels = row < UPPER_ROWS ? upper + row * (RASTER_BYTES / 4)
                       : lower + (row - UPPER_ROWS) * (RASTER_BYTES / 4);
            descriptor(caption_tao + 4 * row, pixels, VM4_FLAGS | 020);
        }
        u16 tas = TITLE_TAS + slot * TABLE_BYTES;
        u16 tao = tas + FIELD_ROWS * 4;
        u32 raster = (u32)(base + slot * WINDOW_STEP) << 6;
        for (u16 row = 0; row < TITLE_RASTERS; ++row) {
            descriptor(tao + 4 * row, raster, VM4_FLAGS);
            raster += RASTER_BYTES / 4;
        }
        u32 line = table + tao / 4;
        for (u16 i = 0; i < FIELD_ROWS; ++i) {
            u32 scan = line;
            if (i >= TITLE_TOP + 2 && i < TITLE_TOP + 2 + TITLE_ROWS)
                scan += title_rows[i - TITLE_TOP - 2];
            else if (i >= SLOGAN_TOP + 2 && i < SLOGAN_TOP + 2 + SLOGAN_ROWS)
                scan = table + caption_tao / 4 + (i - SLOGAN_TOP - 2);
            descriptor(tas + 4 * i, scan, 0);
            if (!(i & 15))
                clock_sample();
        }
    }
}

static void prepare_mask(u16 bank)
{
    static const u16 expand[] = {
        0x0000, 0x000f, 0x00f0, 0x00ff, 0x0f00, 0x0f0f, 0x0ff0, 0x0fff,
        0xf000, 0xf00f, 0xf0f0, 0xf0ff, 0xff00, 0xff0f, 0xfff0, 0xffff,
    };
    const u8 *source = title_mask;
    volatile u16 *out = (volatile u16 *)BOOT_WINDOW;
    u16 saved = MMIO16(UR2);
    for (u16 row = 0; row < TITLE_RASTERS; ++row) {
        MMIO16(UR2) = bank;
        for (u16 i = 0; i < MASK_BYTES; ++i) {
            u8 dots = *source++;
            *out++ = ~expand[dots & 15];
            *out++ = ~expand[dots >> 4];
        }
        MMIO16(UR2) = saved;
        clock_sample();
    }

}

static void render(u16 base, u16 slot, u16 phase)
{
#define PAINT_WORD \
    "mov (%[pen])+,%[dots]\n\t" \
    "bic (%[mask])+,%[dots]\n\t" \
    "mov %[dots],(%[out])+\n\t"
    u16 colors[RASTER_WORDS];
    u16 origin = phase ? TITLE_WAVE_WIDTH - phase : 0;
    const u8 *band = title_inks + (origin >> 1);
    for (u16 i = 0; i < RASTER_WORDS; ++i) {
        colors[i] = band[0] | (u16)band[1] << 8;
        band += 2;
    }

    u16 saved_mask = MMIO16(UR2), saved_raster = MMIO16(UR3);
    u16 mask_bank = base + BUFFER_COUNT * WINDOW_STEP;
    u16 raster_bank = base + slot * WINDOW_STEP;
    for (u16 offset = 0; offset < TITLE_RASTERS * RASTER_BYTES; offset += RASTER_BYTES) {
        const volatile u16 *mask = (const volatile u16 *)(BOOT_WINDOW + offset);
        volatile u16 *out = (volatile u16 *)(RASTER_WINDOW + offset);
        const u16 *pen = colors;
        u16 count = RASTER_WORDS / 4, dots;
        /* The module runs in UR6. Restore the kernel's windows before any call. */
        MMIO16(UR2) = mask_bank;
        MMIO16(UR3) = raster_bank;
        __asm__ volatile (
            "1:\n\t"
            PAINT_WORD PAINT_WORD PAINT_WORD PAINT_WORD
            "sob %[count],1b"
            : [pen] "+&r"(pen), [mask] "+&r"(mask), [out] "+&r"(out),
              [count] "+&r"(count), [dots] "=&r"(dots)
            : : "cc", "memory"
        );
        MMIO16(UR3) = saved_raster;
        MMIO16(UR2) = saved_mask;
        clock_sample();
    }
#undef PAINT_WORD
}

static void palette(u16 offset, const u16 *colors, u16 count)
{
    u8 high[16], low[16];
    for (u16 i = 0; i < count; ++i) {
        u16 rgb = colors ? colors[i] : 0;
        high[i] = rgb >> 8;
        low[i] = rgb;
    }
    graphics_write(2, offset, high, count);
    graphics_write(2, offset + 256, low, count);
}

/* A complete copy of the lettering follows each buffered title. Its last four
   rows occupy a separate slice of the free space following the common mask. */
static void slogan_strip(u16 bank, u16 offset, u16 row_start, u16 rows,
                         u16 first, u16 end, u16 front, u16 clear)
{
    u16 saved = MMIO16(UR2);
    if (clear) {
        volatile u16 *out = (volatile u16 *)(BOOT_WINDOW + offset);
        for (u16 row = 0; row < rows; ++row) {
            MMIO16(UR2) = bank;
            for (u16 i = 0; i < RASTER_WORDS; ++i)
                *out++ = 0;
            MMIO16(UR2) = saved;
            clock_sample();
        }
        return;
    }
    for (u16 band = first; band < end; ++band) {
        u16 age = front - band;
        u16 tint = age == 1 ? 0xcccc : age == 2 ? 0x8888 : age == 3 ? 0x4444 : 0;
        volatile u16 *out = (volatile u16 *)(BOOT_WINDOW + offset) + band * 2;
        const u16 *src = slogan_raster + row_start * RASTER_WORDS + band * 2;
        u16 count = rows, dots;
        MMIO16(UR2) = bank;
        __asm__ volatile (
            "1: mov (%[src])+,%[dots]\n\t"
            "bis %[tint],%[dots]\n\t"
            "mov %[dots],(%[out])+\n\t"
            "mov (%[src])+,%[dots]\n\t"
            "bis %[tint],%[dots]\n\t"
            "mov %[dots],(%[out])+\n\t"
            "add %[skip],%[src]\n\t"
            "add %[skip],%[out]\n\t"
            "sob %[count],1b"
            : [src] "+&r"(src), [out] "+&r"(out), [count] "+&r"(count), [dots] "=&r"(dots)
            : [tint] "r"(tint), [skip] "i"(RASTER_BYTES - 4)
            : "cc", "memory"
        );
        MMIO16(UR2) = saved;
        clock_sample();
    }
}

static void draw_slogan(u16 base, u16 slot, u16 previous, u16 front, u16 clear)
{
    if (previous == front && !clear)
        return;
    u16 first = previous > 3 ? previous - 3 : 0;
    u16 end = clear || front > SCAN_BANDS ? SCAN_BANDS : front;
    slogan_strip(base + slot * WINDOW_STEP, SLOGAN_OFFSET, 0, UPPER_ROWS,
                 first, end, front, clear);
    slogan_strip(base + BUFFER_COUNT * WINDOW_STEP,
                 SLOGAN_OFFSET + slot * LOWER_ROWS * RASTER_BYTES, UPPER_ROWS, LOWER_ROWS,
                 first, end, front, clear);
}

static u8 wait_until(u32 start, u32 deadline)
{
    u16 idle = 0;
    u32 previous = clock_ticks();
    while (previous - start < deadline) {
        u32 now = clock_ticks();
        if (now != previous) {
            previous = now;
            idle = 0;
        } else if (++idle == 0) {
            return 0;  /* A stopped timer must still allow the console to open. */
        }
    }
    return 1;
}

static void play(u16 base)
{
    u16 slot = 0, phase = 0, frame = 0;
    u16 progress[BUFFER_COUNT] = {0};
    u32 start = clock_ticks();
    graphics_table(TITLE_TAS);
    for (u32 deadline = FRAME_TICKS; deadline < SHOW_TICKS; deadline += FRAME_TICKS) {
        (void)keyboard_poll();
        u16 next = slot == BUFFER_COUNT - 1 ? 0 : slot + 1;
        phase += WAVE_STEP;
        if (phase >= TITLE_WAVE_WIDTH)
            phase -= TITLE_WAVE_WIDTH;
        render(base, next, phase);
        ++frame;
        u16 front = frame > SCAN_START ? frame - SCAN_START : 0;
        if (front > SCAN_BANDS + 3)
            front = SCAN_BANDS + 3;
        draw_slogan(base, next, progress[next], front, 0);
        progress[next] = front;
        if (!wait_until(start, deadline)) {
            graphics_table(CONSOLE_TAS);
            return;
        }
        if (clock_ticks() - start < deadline + FRAME_TICKS) {
            graphics_table(TITLE_TAS + next * TABLE_BYTES);
            slot = next;
        }
    }
    (void)wait_until(start, SHOW_TICKS);
    graphics_table(CONSOLE_TAS);
}

u16 module_main(u16 op, void *arg)
{
    (void)op;
    (void)arg;
    BankRef lease;
    u16 status = bank_claim(SPLASH_OWNER, BUFFER_COUNT + 1, &lease);
    if (status)
        return status;
    u16 base = bank_base(SPLASH_OWNER, &lease);
    prepare_mask(base + BUFFER_COUNT * WINDOW_STEP);
    for (u16 slot = 0; slot < BUFFER_COUNT; ++slot)
        draw_slogan(base, slot, 0, 0, 1);
    prepare_tables(base);
    render(base, 0, 0);
    palette(VM4_PALETTE, title_palette, 16);
    palette(VM4_PALETTE + 16, slogan_colors, 16);
    play(base);
    /* Let VU1 retire the last title field before recycling its palette and raster. */
    (void)wait_until(clock_ticks(), FRAME_TICKS);
    palette(VM4_PALETTE, 0, 16);
    palette(VM4_PALETTE + 16, 0, 16);
    return bank_release(SPLASH_OWNER, &lease);
}
