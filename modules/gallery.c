#include "banks.h"
#include "display.h"
#include "system_tools.h"
#include "volume2.h"
#include "native.h"

#define SND2 0161014
#define MIX2 0161024
#define STRIDE 208
#define PAGE_ROWS (BANK_BYTES / STRIDE)
#define PAGES ((RASTER_ROWS + PAGE_ROWS - 1) / PAGE_ROWS)
#define ROW_GAP (BANK_BYTES - PAGE_ROWS * STRIDE)
#define HISTORY 4096
#define MASK (HISTORY - 1)
#define VM4_DENSE (14u << 6)

typedef struct {
    u16 first, length, checksum, art_top, art_end;
} Slide;

static BankRef surface, spare;
static Block source;
static u8 history[HISTORY];
static u32 package_lba, lba;
static u16 remaining, at, checksum, error;
static u8 sound_on;

static void tone(u16 scene, u8 enabled)
{
    enabled = enabled && system_sound;
    if (enabled) {
        static const u16 notes[] = {3822, 3410, 3040, 2868};
        u16 divisor = notes[(scene - 1) & 3];
        MMIO16(PIT_CONTROL) = 0266;
        MMIO16(SND2) = (u8)divisor;
        MMIO16(SND2) = divisor >> 8;
        MMIO16(PIT_MIXER) = 0234;
        MMIO16(MIX2) = 12;
    } else if (sound_on) {
        MMIO16(PIT_CONTROL) = 0266;
        MMIO16(PIT_MIXER) = 0264;
    }
    sound_on = enabled;
}

static u16 find_slide(u16 scene, Slide *slide, u8 lesson)
{
    VolumeRequest file = {.parent = V2_CORE, .name = "TOUR.BIN"};
    if (lesson) text_copy(file.name, "LEARN.BIN", sizeof(file.name));
    u16 status = volume_call(V2_MOUNT, 0);
    if (!status)
        status = volume_call(V2_FIND, &file);
    if (!status)
        status = volume_call(V2_EXTENT, &file);
    if (status)
        return status;
    package_lba = file.offset;
    status = ide_read_lba(package_lba + (scene - 1) / 50, &source);
    if (status)
        return status;
    if (source.words[0] != 0x444e || source.words[1] != 0x3853 ||
        source.words[2] != 1 || source.words[3] != (lesson ? LESSON_SLIDES : TOUR_SLIDES))
        return DN_FORMAT;
    if (crc16(CRC_START, source.bytes, SECTOR_BYTES - 2) != source.words[255])
        return DN_CRC;
    const u16 *entry = source.words + 4 + (scene - 1) % 50 * 5;
    slide->first = entry[0];
    slide->length = entry[1];
    slide->checksum = entry[2];
    slide->art_top = entry[3];
    slide->art_end = entry[4];
    u16 blocks = (slide->length + (u32)SECTOR_BYTES - 1) >> 9;
    if (!slide->first || slide->first >= file.count || slide->length <= 64 ||
        blocks > file.count - slide->first ||
        slide->art_top > slide->art_end || slide->art_end > RASTER_ROWS)
        return DN_FORMAT;
    return DN_OK;
}

static u8 byte(void)
{
    if (error)
        return 0;
    if (!remaining) {
        error = DN_FORMAT;
        return 0;
    }
    if (at == SECTOR_BYTES) {
        error = ide_read_lba(lba++, &source);
        if (error)
            return 0;
        checksum = crc16(checksum, source.bytes,
                         remaining < SECTOR_BYTES ? remaining : SECTOR_BYTES);
        at = 0;
    }
    --remaining;
    return source.bytes[at++];
}

static u16 unpack(const Slide *slide, const BankRef *target, u16 *colors)
{
    lba = package_lba + slide->first;
    remaining = slide->length;
    at = SECTOR_BYTES;
    checksum = CRC_START;
    error = 0;
    for (u8 i = 0; i < 32; ++i) {
        u16 lo = byte();
        colors[i] = lo | ((u16)byte() << 8);
    }
    u16 written = 0, from = 0, match = 0;
    u8 flags = 0, bits = 0, page_rows = 0;
    u8 row[STRIDE];
    u32 offset = 0;
    for (u16 y = 0; y < RASTER_ROWS; ++y) {
        for (u16 x = 0; x < STRIDE; ++x) {
            u8 value;
            if (!match) {
                if (!bits) {
                    flags = byte();
                    bits = 8;
                }
                if (flags & 1) {
                    u16 lo = byte();
                    u16 hi = byte();
                    u16 distance = (lo | ((hi & 15) << 8)) + 1;
                    match = (hi >> 4) + 3;
                    if (distance > written || match > RASTER_ROWS * (u16)STRIDE - written)
                        return DN_FORMAT;
                    from = written - distance;
                }
                flags >>= 1;
                --bits;
            }
            if (match) {
                value = history[from++ & MASK];
                --match;
            } else {
                value = byte();
            }
            history[written++ & MASK] = row[x] = value;
        }
        if (error)
            return error;
        u16 status = bank_write(GALLERY_OWNER, target, offset, row, sizeof(row));
        if (status)
            return status;
        offset += STRIDE;
        if (++page_rows == PAGE_ROWS) {
            page_rows = 0;
            offset += ROW_GAP;
        }
        keyboard_sample();
    }
    if (remaining || match)
        return DN_FORMAT;
    return checksum == slide->checksum ? DN_OK : DN_CRC;
}

static void palette(const u16 *colors)
{
    u8 high[32], low[32];
    for (u8 i = 0; i < 32; ++i) {
        high[i] = colors[i] >> 8;
        low[i] = colors[i];
    }
    graphics_write(2, 128, high, sizeof(high));
    graphics_write(2, 384, low, sizeof(low));
}

static void input_table(void)
{
    u32 table = ((u32)video_bank << 6) + BANK_BYTES / 2;
    for (u16 i = 0; i < 313; ++i) {
        u16 y = i >= 2 && i < RASTER_ROWS + 2 ? i - 2 : 0;
        u16 base = native_capture == NATIVE_LANGUAGE && y >= 257 ? CONSOLE_TAO : GRAPHICS_TAO;
        u32 line = table + base / 4 + y;
        u16 descriptor[2] = {(u16)line, (u16)(line >> 16)};
        graphics_write(2, GRAPHICS_TAS + 4 * i, descriptor, sizeof(descriptor));
    }
}

static void descriptors(const Slide *slide, const BankRef *target)
{
    u32 address = (u32)bank_base(GALLERY_OWNER, target) << 6;
    u8 rows = 0;
    for (u16 y = 0; y < RASTER_ROWS; ++y) {
        u16 flags = (5u << 10) | VM4_DENSE;
        if (y >= slide->art_top && y < slide->art_end)
            flags |= 020;
        u16 descriptor[2] = {(u16)address, (u16)(address >> 16) | flags};
        graphics_write(2, GRAPHICS_TAO + 4 * y, descriptor, sizeof(descriptor));
        address += STRIDE / 4;
        if (++rows == PAGE_ROWS) {
            rows = 0;
            address += ROW_GAP / 4;
        }
        keyboard_sample();
    }
    input_table();
}

static void discard(BankRef *slot)
{
    BankRef saved = *slot;
    if (saved.serial)
        bank_release(GALLERY_OWNER, &saved);
    slot->serial = 0;
}

u16 module_main(u16 scene, void *arg)
{
    if (scene == GALLERY_TEST) {
        /* Local PIT only. Keep sampling keys and bound a stalled timer. */
        static const u8 melody[] = {1, 3, 4, 3, 2, 1};
        for (u8 i = 0; i < sizeof(melody); ++i) {
            tone(melody[i], 1);
            u32 start = clock_ticks();
            u16 left = 16000;
            while (clock_ticks() - start < 320000UL && --left)
                keyboard_sample();
            if (!left) {
                tone(0, 0);
                return DN_TIMEOUT;
            }
        }
        tone(0, 0);
        return DN_OK;
    }
    if (scene == GALLERY_INPUT) {
        input_table();
        return DN_OK;
    }
    if (!scene || scene == GALLERY_MUTE) {
        tone(0, 0);
        if (!scene) {
            discard(&surface);
            discard(&spare);
        }
        return DN_OK;
    }
    u8 lesson = ((u16)arg & 0xfffe) == 256;
    if (scene > (lesson ? LESSON_SLIDES : TOUR_SLIDES))
        return DN_INVALID;
    u8 audible = lesson ? ((u16)arg & 1) : arg != 0;
    if (graphics_active == scene && surface.serial) {
        tone(scene, audible);
        return DN_OK;
    }
    Slide slide;
    u16 status = find_slide(scene, &slide, lesson);
    if (status)
        return status;
    BankRef target = surface;
    if (!target.serial) {
        status = bank_claim(GALLERY_OWNER, PAGES, &target);
        if (status)
            return status;
        surface = target;
    } else {
        BankRef next = spare;
        if (next.serial || !bank_claim(GALLERY_OWNER, PAGES, &next)) {
            spare = surface;
            surface = target = next;
        }
    }
    u16 colors[32];
    if (graphics_active && !spare.serial) {
        memset(colors, 0, sizeof(colors));
        palette(colors);
    }
    graphics_active = 255;
    status = unpack(&slide, &target, colors);
    if (status) {
        graphics_restore();
        discard(&surface);
        discard(&spare);
        return status;
    }
    descriptors(&slide, &target);
    palette(colors);
    graphics_table(GRAPHICS_TAS);
    graphics_active = scene;
    tone(scene, audible);
    return DN_OK;
}
