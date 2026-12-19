#include "abi.h"
#include "banks.h"
#include "display.h"
#include "expansion.h"
#include "panel.h"
#include "tools_ui.h"
#include "v2_file.h"
#include "window.h"

enum { ID, CTL, KEY, VID, MADRL, MADRH, MDAT, DSK };
enum { ROM = 1, FONT, DISK, RUNNING };
enum { BASIC, DSK_IMAGE, SIDE_A, SIDE_B };
#define PRINCE_A "PRINCEA.NIB"
#define PRINCE_B "PRINCEB.NIB"
#define NIB_BYTES (35UL * 6656)
#define APPLE_MODE 0260
#define CARD(r) MMIO16(base + 2 * (r))

static u16 base, folder, serial, checksum;
static u32 pos, size;
static u8 stage, disk_boot, pending, index_key, choice, prince_keys;
#define SLOTS 8
static char disks[SLOTS][NAME_CAP], mounted[NAME_CAP];
static u8 count, more;
static u16 page;
static char keys[LINE_MAX + 1];
static const char *message;

static void address(u32 p)
{
    CARD(MADRL) = p;
    CARD(MADRH) = p >> 16;
}

#define APPLE_TOP (UI_TEXT_TOP + UI_ROW_SCANS)
#define COLOR_STRIDE 208
#define COLOR_MARGIN 24
#define COLOR_WINDOW (BOOT_WINDOW + BANK_BYTES) /* UR3, as in splash.c */
#define COLOR_ROWS (BANK_BYTES / COLOR_STRIDE)
#define VIDEO_BATCH 32
static BankRef surface;
typedef struct { u16 bank, dest; } Scan;
static Scan scans[192];
static u8 visible;
static u8 formats[192];

_Static_assert(COLOR_STRIDE == 2 * COLOR_MARGIN + 80 * sizeof(u16), "A2PICO VID row");

/* The module runs in UR6. Borrow UR3 only inside the assembly blocks,
   restoring the kernel map before any calls. Clear just the outside
   margins once when the surface is allocated, including on reuse. */
static void clear_margins(u16 bank)
{
    u16 *out = (u16 *)COLOR_WINDOW;
    u16 saved = MMIO16(UR3), rows = COLOR_ROWS, words;
    MMIO16(UR3) = bank;
    __asm__ volatile (
        "1: mov %[width],%[words]\n\t"
        "2: clr %c[step](%[out])\n\t"
        "clr (%[out])+\n\t"
        "sob %[words],2b\n\t"
        "add %[step],%[out]\n\t"
        "sob %[rows],1b"
        : [out] "+&r"(out), [rows] "+&r"(rows), [words] "=&r"(words)
        : [width] "i"(COLOR_MARGIN / 2),
          [step] "i"(COLOR_STRIDE - COLOR_MARGIN)
        : "cc", "memory"
    );
    MMIO16(UR3) = saved;
}

static void descriptor(u16 y, u32 word_address, u16 mode)
{
    u16 line[2] = {(u16)word_address, (u16)(word_address >> 16) | (5u << 10) | (mode << 6)};
    ui_video_line(APPLE_TOP + y, line);
}

static void hide(void)
{
    if (!visible) return;
    /* The next console page replaces the whole Apple surface at once. */
    ui_video_line(0, 0);
    visible = 0;
}

static u16 surface_open(void)
{
    BankRef ref;
    u16 status = bank_claim(COLOR_OWNER, (192 + COLOR_ROWS - 1) / COLOR_ROWS, &ref);
    if (status) return status;
    surface = ref;
    /* bank_claim keeps these pages contiguous and pinned until stop(). */
    u16 bank = bank_base(COLOR_OWNER, &ref);
    if (!bank) return DN_INVALID;
    u16 offset = 0;
    clear_margins(bank);
    for (u16 y = 0; y < 192; ++y) {
        if (offset > BANK_BYTES - COLOR_STRIDE) {
            bank += WINDOW_STEP;
            clear_margins(bank);
            offset = 0;
        }
        scans[y].bank = bank;
        scans[y].dest = COLOR_WINDOW + offset + COLOR_MARGIN;
        offset += COLOR_STRIDE;
    }
    // A2HOST's Lo-Res palette and the white text entry in VM2.
    static const u8 palette[] = {
        0000,0035,0116,0137,0241,0222,0303,0333,0154,0174,0222,0277,0340,0332,0357,0377,
        0000,0344,0147,0077,0004,0373,0167,0027,0200,0137,0373,0032,0267,0361,0362,0377
    };
    u8 bytes[16];
    memcpy(bytes, palette, 16);
    graphics_write(2, 128, bytes, 16);
    memcpy(bytes, palette+16, 16);
    graphics_write(2, 384, bytes, 16);
    memset(bytes, 0, 16);
    bytes[15] = 255;
    graphics_write(2, 64, bytes, 16);
    graphics_write(2, 320, bytes, 16);
    return DN_OK;
}

/* Spell out the transfers so GCC accounts for their size in branch ranges. */
#define VID_WORD "mov (%[port]),(%[out])+\n\t"
#define VID_TEN VID_WORD VID_WORD VID_WORD VID_WORD VID_WORD \
                VID_WORD VID_WORD VID_WORD VID_WORD VID_WORD
static void video(void)
{
    volatile u16 *port = &CARD(VID);
    u16 saved = MMIO16(UR3);
    /* Bound the work per window event even if every scan changes. */
    for (u8 i = 0; i < VIDEO_BATCH; ++i) {
        u16 header = *port;
        if (header == 0xffff) return;
        u8 y = (u8)header;
        if (y >= 192) {
            /* Consume the payload even on a malformed header. */
            for (u8 j = 0; j < 80; ++j) (void)*port;
            continue;
        }
        const Scan *scan = &scans[y];
        u16 *out = (u16 *)scan->dest;
        /* Each read advances VID. Exactly 80 words, even at a bank edge. */
        MMIO16(UR3) = scan->bank;
        __asm__ volatile (
            "nop\n\t"
            VID_TEN VID_TEN VID_TEN VID_TEN
            VID_TEN VID_TEN VID_TEN VID_TEN
            : [out] "+&r"(out)
            : [port] "r"(port)
            : "cc", "memory"
        );
        MMIO16(UR3) = saved;
        u8 mode = (header & 0x100) ? 13 : 14;
        if (formats[y] != mode) {
            u16 offset = scan->dest - (COLOR_WINDOW + COLOR_MARGIN);
            descriptor(y, ((u32)scan->bank << 6) + offset / 4, mode);
            formats[y] = mode;
            visible = 1;
        }
    }
}

#undef VID_TEN
#undef VID_WORD

static void stop(void)
{
    if (stage && base) {
        CARD(CTL) = APPLE_MODE;
        CARD(DSK) = 040;
    }
    hide();
    if (surface.serial) {
        BankRef ref = surface;
        bank_release(COLOR_OWNER, &ref);
        surface.serial = 0;
    }
    stage = pending = index_key = 0;
    if (panel.a2 == PANEL_READY)
        panel.a2 = PANEL_FOUND;
}

static u16 resource(const char *name, u32 bytes)
{
    VolumeRequest file;
    u16 status = v2_named(folder, name, V2_FIND, &file);
    if (status)
        return status;
    if (file.kind != V2_FILE || file.bytes != bytes)
        return DN_FORMAT;
    size = bytes;
    serial = file.id;
    checksum = CRC_START;
    pos = 0;
    return DN_OK;
}

static u16 upload(void)
{
    u16 length = size - pos < 512 ? (u16)(size - pos) : 512;
    VolumeRequest file = {.id = serial, .offset = pos, .count = length,
                          .buffer = abi_mailbox.buffer.bytes};
    u16 status = volume_call(V2_READ, &file);
    if (status || file.count != length)
        return status ? status : DN_FORMAT;
    checksum = crc16(checksum, abi_mailbox.buffer.bytes, length);
    u32 target = stage == FONT ? 0x17000UL + pos : stage == DISK ? 0x20000UL + pos :
                 pos == 16384 ? 0x17800UL : 0x18000UL + pos;
    address(target);
    for (u16 i = 0; i < length / 2; ++i)
        CARD(MDAT) = stage == ROM && pos == 16384 && !disk_boot ? 0 : abi_mailbox.buffer.words[i];
    pos += length;
    if (pos != size)
        return DN_OK;
    status = volume_call(V2_GET, &file);
    if (status || checksum != file.crc)
        return status ? status : DN_CRC;
    if (stage == ROM) {
        stage = FONT;
        return resource("A2ECHR.BIN", 2048);
    }
    if (stage == FONT && disk_boot) {
        stage = DISK;
        return resource(mounted, disk_boot == SIDE_A ? NIB_BYTES : 143360UL);
    }
    if (disk_boot) {
        address(0x20000UL);
        /* Drive 1, write protected. Format 2 uses the original NIB tracks. */
        CARD(DSK) = disk_boot >= SIDE_A ? 0x1210 : 0x1010;
    }
    if (surface.serial) {
        CARD(CTL) = APPLE_MODE | 1; /* Resume the paused Apple without a cold reset. */
    } else {
        status = surface_open();
        if (status) return status;
        CARD(CTL) = APPLE_MODE | 5;
    }
    stage = RUNNING;
    CARD(VID) = 1;
    panel.a2 = PANEL_READY;
    message = "Apple IIe работает. Ввод: apple ТЕКСТ";
    return DN_BUSY;
}

static u16 directory(void)
{
    VolumeRequest path;
    u16 status = volume_call(V2_MOUNT, 0);
    if (!status) status = v2_named(0, "APPS", V2_FIND, &path);
    if (!status) status = v2_named(path.id, "A2PICO", V2_FIND, &path);
    if (status || path.kind != V2_DIRECTORY) return DN_MISSING;
    folder = path.id;
    return DN_OK;
}

/* Only A is bootable. B is mounted on demand into the same 280 KiB pool. */
static u8 image(const char *name)
{
    if (text_equal(name, PRINCE_A)) return SIDE_A;
    u16 n = text_length(name);
    return n > 4 && text_equal(name + n - 4, ".DSK") ? DSK_IMAGE : BASIC;
}

static u16 flip(void)
{
    u8 next = disk_boot == SIDE_A ? SIDE_B : SIDE_A;
    const char *name = next == SIDE_A ? PRINCE_A : PRINCE_B;
    u16 status = resource(name, NIB_BYTES);
    if (status) return status;
    text_copy(mounted, name, NAME_CAP);
    CARD(CTL) = APPLE_MODE;
    CARD(DSK) = 040;
    hide();
    disk_boot = next;
    stage = DISK;
    message = next == SIDE_A ? "Prince of Persia   Сторона A" : "Prince of Persia   Сторона B";
    return DN_BUSY;
}

static u16 scan(u16 wanted)
{
    u16 skip = wanted * SLOTS;
    choice = count = more = 0;
    page = wanted;
    u16 status = directory();
    VolumeRequest item = {.parent = folder};
    if (!status) {
        while (!(status = volume_call(V2_NEXT, &item))) {
            u8 kind = image(item.name);
            if (item.kind != V2_FILE || !kind ||
                item.bytes != (kind == SIDE_A ? NIB_BYTES : 143360UL)) continue;
            if (skip) { --skip; continue; }
            if (count == SLOTS) { more = 1; break; }
            text_copy(disks[count++], item.name, NAME_CAP);
        }
        if (status == DN_MISSING) status = DN_OK;
    }
    message = status ? "Ошибка каталога APPS/A2PICO." :
              count ? "A2PICO найдена." : "Нет дискет.";
    return DN_BUSY;
}

static u16 start(const char *disk)
{
    if (!base) return DN_BUSY;
    if (directory()) return DN_MISSING;
    u8 kind = disk ? image(disk) : BASIC;
    if (disk) {
        if (!kind) return DN_FORMAT;
        VolumeRequest file;
        if (v2_named(folder, disk, V2_FIND, &file) || file.kind != V2_FILE ||
            file.bytes != (kind == SIDE_A ? NIB_BYTES : 143360UL)) return DN_MISSING;
        text_copy(mounted, disk, NAME_CAP);
    }
    stop();
    u16 status = resource("A2EROM.BIN", 16640);
    if (status) {
        message = "Проверьте A2EROM.BIN и A2ECHR.BIN в APPS/A2PICO.";
        return DN_BUSY;
    }
    CARD(CTL) = APPLE_MODE;
    CARD(DSK) = 040;
    disk_boot = kind;
    prince_keys = 0;
    stage = ROM;
    for (u8 row = 4; row <= 22; ++row) window_row(row, "", UI_REPLY, -1);
    message = !disk ? "Загрузка ПЗУ Apple IIe..." :
              kind == SIDE_A ? "Загрузка ПЗУ и PRINCEA.NIB" :
              text_equal(mounted, "BOOT.DSK") ? "Загрузка ПЗУ и BOOT.DSK..." : "Загрузка ПЗУ и дискеты...";
    return DN_BUSY;
}

static u16 launch(u8 slot)
{
    if (slot > count) return DN_INVALID;
    return start(slot ? disks[slot - 1] : 0);
}

static u16 command(const char *line)
{
    if (tool_word(line, "basic") || tool_word(line, "бейсик") || tool_word(line, "1")) return start(0);
    if (tool_word(line, "boot disk") || tool_word(line, "загрузи диск") || tool_word(line, "prodos")) return start("BOOT.DSK");
    if (tool_word(line, "prince")) return start(PRINCE_A);
    if (tool_word(line, "karateka")) return start("KARATEKA.DSK");
    if (base && tool_word(line, "дискеты")) {
        stop();
        for (u8 row = 3; row <= 22; ++row) window_row(row, "", UI_REPLY, -1);
        return scan(0);
    }
    const char *arg = tool_arg(line, "загрузи диск");
    if (!arg) arg = line;
    if (*arg >= '1' && *arg <= '9' && !arg[1]) return launch(*arg - '1');
    char name[NAME_CAP];
    const char *tail = tool_name(arg, name);
    if (tail && !*tail && image(name)) return start(name);
    const char *s = tool_arg(line, "apple");
    if (!s) return DN_UNHANDLED;
    if (stage != RUNNING || pending) return DN_INVALID;
    u16 n = text_length(s);
    if (n >= sizeof(keys)) return DN_INVALID;
    for (u16 i = 0; i < n; ++i)
        if ((u8)s[i] < 32 || (u8)s[i] > 126) return DN_INVALID;
    memcpy(keys, s, n);
    keys[n] = 13;
    index_key = 0;
    pending = n + 1;
    return DN_OK;
}

u16 module_main(u16 op, void *arg)
{
    switch (op) {
    case WIN_OPEN:
        base = a2_card_base();
        panel.a2 = base ? PANEL_FOUND : PANEL_ABSENT;
        if (base && CARD(13) < 0x0101)
            base = 0;
        if (base) scan(0);
        else message =
                         "Карта A2PICO не найдена.";
        return DN_OK;
    case WIN_DRAW:
        if (stage != RUNNING) {
            window_row(2, message, UI_REPLY, -1);
            if (!base) return DN_OK;
            if (stage) {
                char bar[38] = " [                                ]";
                u16 blocks = pos >> 9;
                u8 cells = stage == DISK ? blocks / (disk_boot >= SIDE_A ? 14 : 9) :
                           stage == FONT ? pos >> 6 : blocks;
                for (u8 i = 0; i < cells && i < 32; ++i) bar[i+2] = '=';
                window_row(6, stage == DISK ? mounted :
                              stage == FONT ? " 2        Шрифт    A2ECHR.BIN" : " 1        ПЗУ      A2EROM.BIN", UI_COMMAND, -1);
                window_row(8, bar, UI_QUESTION, -1);
                window_row(22, " АР2   Закрыть", UI_REPLY, -1);
            } else {
                window_row(4, " APPLE IIe    /APPS/A2PICO      DSK / NIB   Чтение", UI_COMMAND, -1);
                window_row(5, page ? " Вверх   Предыдущая страница" : "", UI_REPLY, -1);
                window_row(6, choice ? "    1    BASIC" : " >  1    BASIC", choice ? UI_REPLY : UI_QUESTION, -1);
                for (u8 i = 0; i < SLOTS; ++i) {
                    char row[48] = "    2    ";
                    if (i < count) {
                        const char *name = disks[i];
                        row[4] += i;
                        if (choice == i+1) row[1] = '>';
                        text_copy(row+9, text_equal(name, "BOOT.DSK") ? "ProDOS          " :
                                         text_equal(name, PRINCE_A) ? "Prince of Persia" :
                                         text_equal(name, "KARATEKA.DSK") ? "Karateka        " :
                                         "Дискета         ", 17);
                        row[25] = ' ';
                        text_copy(row+26, name, NAME_CAP);
                    } else row[0] = 0;
                    window_row(7+i, row, choice == i+1 ? UI_QUESTION : UI_REPLY, -1);
                }
                window_row(15, more ? " Вниз   Следующая страница" : "", UI_REPLY, -1);
                window_row(17, " УПРАВЛЕНИЕ", UI_COMMAND, -1);
                window_row(19, window_active == WIN_MANUAL ?
                    " Вверх / вниз   ВК или щелчок   Цифра для запуска" :
                    " Бейсик    Загрузи диск 2    Каратека", UI_REPLY, -1);
                window_row(20, " Принц Персии   Стрелки   УПР+Н сменить сторону A/B", UI_REPLY, -1);
                window_row(21, " Дискеты или УПР+О   Сброс Apple и выбор дискеты", UI_REPLY, -1);
                window_row(22, " УПР+Х   Справка                    АР2   Выход", UI_COMMAND, -1);
            }
        }
        if (stage == RUNNING) {
            memset(formats, 0, sizeof(formats));
            CARD(VID) = 1;
        }
        return DN_OK;
    case WIN_APP_LINE: return command(((WindowLine *)arg)->line);
    case WIN_EVENT: {
        u8 key = ((WindowEvent *)arg)->key;
        if (key == KEY_ESCAPE) return DN_DONE;
        if (base && key == KEY_APP_OPEN) return command("дискеты");
        if (!stage && base) {
            WindowEvent *e = arg;
            if (key == KEY_DOWN || key == KEY_UP) {
                if (key == KEY_DOWN) {
                    if (choice < count) ++choice;
                    else if (more) { scan(page+1); choice = count != 0; }
                } else if (choice <= 1 && page) { scan(page-1); choice = count; }
                else if (choice) --choice;
                return DN_BUSY;
            }
            if (key == KEY_ENTER) return launch(choice);
            if (key >= '1' && key <= '1'+count) return launch(key - '1');
            if ((e->button & 040) && e->row >= 6 && e->row <= 6+count)
                return launch(e->row - 6);
        }
        if (stage && stage != RUNNING) {
            u8 before = stage;
            u16 status = upload();
            if (status && status != DN_BUSY) {
                stop();
                message = "Ошибка чтения или CRC ПЗУ, шрифта или дискеты.";
                return DN_BUSY;
            }
            return before != stage || !(pos & 16383) ? DN_BUSY : status;
        }
        if (stage == RUNNING) {
            if (key == KEY_APP_NEW && disk_boot >= SIDE_A) return flip();
            if (disk_boot >= SIDE_A && key >= KEY_LEFT && key <= KEY_DOWN) {
                /* The supplied IIe game defaults to a joystick. Ctrl+K selects
                   its keyboard. Wait for the key latch before sending direction. */
                key = "JLIK"[key - KEY_LEFT];
                if (!prince_keys && !pending) {
                    prince_keys = 1;
                    CARD(KEY) = 11;
                    keys[0] = key;
                    index_key = 0;
                    pending = 1;
                    key = 0;
                }
            } else if (key == KEY_LEFT) key = 8;
            else if (key == KEY_RIGHT) key = 21;
            else if (key == KEY_UP) key = 11;
            else if (key == KEY_DOWN) key = 10;
            if (key && key < 128 && !pending) CARD(KEY) = key;
            if (pending && !(CARD(KEY) & 128)) {
                CARD(KEY) = keys[index_key++];
                --pending;
            }
            if (window_active != WIN_BACKGROUND) video();
        }
        return DN_OK;
    }
    case WIN_SUSPEND: hide(); return DN_OK;
    case WIN_RELEASE: stop(); return DN_OK;
    default: return DN_OK;
    }
}
