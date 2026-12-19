#include "abi.h"
#include "banks.h"
#include "display.h"
#include "fs_layout.h"
#include "tools_ui.h"
#include "window.h"

#define IMAGE_STRIDE 208
#define IMAGE_ROWS (BANK_BYTES / IMAGE_STRIDE)
#define IMAGE_BANKS ((RASTER_ROWS + IMAGE_ROWS - 1) / IMAGE_ROWS)
#define IMAGE_SCREEN 0xf0

static BankRef surface;
static VolumeRequest source;
static u32 pixels, verified;
static u16 width, height, stride, row, checksum, colors[16];
static u8 depth, top_down, palette_size, building, ready;

static u16 little16(const u8 *p)
{
    return p[0] | ((u16)p[1] << 8);
}

static u32 little32(const u8 *p)
{
    return little16(p) | ((u32)little16(p + 2) << 16);
}

static void close_image(void)
{
    if (graphics_active == IMAGE_SCREEN)
        graphics_restore();
    if (surface.serial)
        bank_release(IMAGE_OWNER, &surface);
    surface.serial = building = ready = 0;
}

static u16 read(u8 device, u16 id, u32 position, u16 size)
{
    VolumeRequest r = {.id = id, .offset = position, .count = size,
                       .buffer = abi_mailbox.buffer.bytes};
    u16 status = volume_on(device, V2_READ, &r);
    return status ? status : r.count == size ? DN_OK : DN_FORMAT;
}

static u16 start(u8 device, u16 id)
{
    if (building)
        return DN_BUSY;
    VolumeRequest file = {.id = id};
    u16 status = volume_on(device, V2_GET, &file);
    if (status)
        return status;
    if (file.kind != V2_FILE || !bitmap_name(file.name) || file.bytes < 62)
        return DN_FORMAT;
    status = read(device, id, 0, 54);
    if (status)
        return status;
    const u8 *header = abi_mailbox.buffer.bytes;
    u32 w = little32(header + 18), h = little32(header + 22);
    u32 start_at = little32(header + 10), colors_used = little32(header + 46);
    u8 reversed = (h >> 31) != 0;
    if (reversed)
        h = 0UL - h;
    u16 bpp = little16(header + 28);
    if (little16(header) != 0x4d42 || little32(header + 14) != 40 ||
        little16(header + 26) != 1 || little32(header + 30) || !w || w > 416 ||
        !h || h > RASTER_ROWS || (bpp != 1 && bpp != 4 && bpp != 8))
        return DN_FORMAT;
    u16 row_bytes = ((w * bpp + 31) >> 5) << 2;
    if (!colors_used)
        colors_used = 1u << bpp;
    if (colors_used > 16 || colors_used > (1u << bpp) ||
        start_at < 54 + 4 * colors_used || start_at > file.bytes ||
        (u32)row_bytes * h > file.bytes - start_at)
        return DN_FORMAT;
    status = read(device, id, 54, colors_used * 4);
    if (status)
        return status;
    close_image();
    status = bank_claim(IMAGE_OWNER, IMAGE_BANKS, &surface);
    if (status)
        return status;
    for (u8 i = 0; i < colors_used; ++i) {
        const u8 *bgr = abi_mailbox.buffer.bytes + 4 * i;
        colors[i] = raster_color(bgr[2], bgr[1], bgr[0]);
    }
    source = file;
    width = w;
    height = h;
    stride = row_bytes;
    palette_size = colors_used;
    depth = bpp;
    top_down = reversed;
    pixels = start_at;
    row = verified = 0;
    checksum = CRC_START;
    building = 1;
    return DN_BUSY;
}

static u16 scan(void)
{
    if (verified < source.bytes) {
        u32 remaining = source.bytes - verified;
        u16 size = remaining > SECTOR_BYTES ? SECTOR_BYTES : remaining;
        u16 status = read(source.device, source.id, verified, size);
        if (status)
            return status;
        verified += size;
        checksum = crc16(checksum, abi_mailbox.buffer.bytes, size);
        return verified == source.bytes && checksum != source.crc ? DN_CRC : DN_OK;
    }
    u8 line[IMAGE_STRIDE];
    memset(line, 0, sizeof(line));
    u16 y = row - (RASTER_ROWS - height) / 2;
    if (y < height) {
        u16 source_row = top_down ? y : height - 1 - y;
        u16 status = read(source.device, source.id, pixels + (u32)stride * source_row, stride);
        if (status)
            return status;
        const u8 *input = abi_mailbox.buffer.bytes;
        u16 x = (416 - width) / 2;
        for (u16 i = 0; i < width; ++i, ++x) {
            u8 sample = depth == 8 ? input[i] : depth == 4 ?
                        (input[i >> 1] >> ((i & 1) ? 0 : 4)) & 15 :
                        (input[i >> 3] >> (7 - (i & 7))) & 1;
            if (sample >= palette_size)
                return DN_FORMAT;
            line[x >> 1] |= sample << ((x & 1) * 4);
        }
    }
    u32 offset = (u32)(row / IMAGE_ROWS) * BANK_BYTES + (row % IMAGE_ROWS) * IMAGE_STRIDE;
    u16 status = bank_write(IMAGE_OWNER, &surface, offset, line, sizeof(line));
    if (status)
        return status;
    if (++row == RASTER_ROWS) {
        building = 0;
        ready = 1;
        return DN_BUSY;
    }
    return DN_OK;
}

static void show(void)
{
    if (graphics_active == IMAGE_SCREEN)
        return;
    u32 base = (u32)bank_base(IMAGE_OWNER, &surface) << 6;
    u32 table = ((u32)video_bank << 6) + BANK_BYTES / 2;
    for (u16 y = 0; y < RASTER_ROWS; ++y) {
        u32 raster = base + (u32)(y / IMAGE_ROWS) * (BANK_BYTES / 4) +
                     (y % IMAGE_ROWS) * (IMAGE_STRIDE / 4);
        u16 line[2] = {(u16)raster, (u16)(raster >> 16) | (5u << 10) | (14u << 6)};
        graphics_write(2, GRAPHICS_TAO + 4 * y, line, sizeof(line));
        keyboard_sample();
    }
    for (u16 i = 0; i < 313; ++i) {
        u16 y = i >= 2 && i < RASTER_ROWS + 2 ? i - 2 : 0;
        u32 address = table + GRAPHICS_TAO / 4 + y;
        u16 line[2] = {(u16)address, (u16)(address >> 16)};
        graphics_write(2, GRAPHICS_TAS + 4 * i, line, sizeof(line));
        keyboard_sample();
    }
    u8 high[16] = {0}, low[16] = {0};
    for (u8 i = 0; i < palette_size; ++i) {
        high[i] = colors[i] >> 8;
        low[i] = colors[i];
    }
    graphics_write(2, 128, high, sizeof(high));
    graphics_write(2, 384, low, sizeof(low));
    graphics_active = IMAGE_SCREEN;
    graphics_table(GRAPHICS_TAS);
}

u16 module_main(u16 op, void *arg)
{
    switch (op) {
    case WIN_OPEN:
        if (arg && arg != (void *)1) {
            const WindowFile *file = arg;
            u16 status = start(file->device, file->id);
            return status == DN_BUSY ? DN_OK : status;
        }
        return DN_OK;
    case WIN_APP_LINE: {
        const char *text = ((const WindowLine *)arg)->line;
        const char *path = tool_arg(text, "открой изображение");
        if (!path)
            path = tool_arg(text, "open image");
        if (!path)
            return DN_UNHANDLED;
        LayoutPath request = {.path = path};
        u16 status = module_call(MOD_LAYOUT, LAYOUT_FIND, &request);
        return status ? status : start(request.item.device, request.item.id);
    }
    case WIN_DRAW:
        if (ready)
            show();
        else {
            section(2, " Просмотр изображений   |   ФАЙЛ");
            window_row(4, building ? " Чтение и проверка BMP..." :
                       " Открой изображение /USER/IMAGES/FILE.BMP", UI_QUESTION, -1);
            section(8, " ПАРАМЕТРЫ              |   ПОДДЕРЖИВАЕТСЯ");
            window_row(10," Формат                     BMP без сжатия", UI_REPLY, -1);
            window_row(11," Размер                     До 416 x 300 точек", UI_REPLY, -1);
            window_row(12," Палитра                    До 16 цветов", UI_REPLY, -1);
            window_row(16," В файловом менеджере выберите рисунок и нажмите 3.", UI_REPLY, -1);
            section(22," Покажи диалог          |   Покажи окно");

        }
        return DN_OK;
    case WIN_EVENT:
        if (((const WindowEvent *)arg)->key == KEY_ESCAPE)
            return DN_DONE;
        if (building) {
            u16 status = scan();
            if (status != DN_OK && status != DN_BUSY)
                close_image();
            return status;
        }
        return DN_OK;
    case WIN_RELEASE:
        close_image();
        return DN_OK;
    default: return DN_OK;
    }
}
