#include "abi.h"
#include "tools_ui.h"
#include "language.h"
#include "mouse.h"

#define DATA_VOLUME PRIMARY
#define PER_PAGE 6

enum Confirmation { NO_CONFIRM, CONFIRM_REMOVE, CONFIRM_RENAME };

typedef struct {
    u32 bytes, moved;
    u16 source, crc, expected, serial;
    u8 device, destination;
    char target[NAME_CAP];
} Copy;

static Copy copy;
static u16 folder, page, shown[PER_PAGE];
static u8 device = DATA_VOLUME, rows, focus, confirmation;
static VolumeRequest change;
static u16 mouse_x = 64, mouse_y = 48;
static u8 mouse_buttons, mouse_pace;

static void help(void)
{
    ui_line("Номер или «открой ИМЯ».");
    ui_line("Диски | IDE/CF | Диск 0 | Диск 1");
    ui_line("Назад | дальше | сначала");
    ui_line("Папка ИМЯ | новый");
    ui_line("Копируй ИМЯ НОВОЕ");
    ui_line("Переименуй ИМЯ НОВОЕ | удали ИМЯ");
    ui_line("АР2 возвращает в диалог.");
}

static void disks(void)
{
    ui_line("Системный диск (IDE/CF). DNFS v2");
    ui_line("Диск 0 (FD0) и Диск 1 (FD1). DNFS v2, чтение и запись");
    VolumeRequest r;
    if (!volume_call(V2_INFO, &r)) {
        ui_text("Данные CF. DNFS v2 ");
        tool_number(r.bytes >> 1);
        ui_line(" КиБ");
        ui_text("Свободно ");
        tool_number(r.offset >> 1);
        ui_line(r.flags ? " КиБ" : " КиБ. Чтение");
    }
}

static u16 show(void)
{
    rows = focus = 0;
    ui_text("Файлы ");
    ui_text(volume_name(device));
    if (folder) {
        VolumeRequest dir = {.id = folder};
        u16 status = volume_on(device, V2_GET, &dir);
        if (status)
            return status;
        ui_text(" / ");
        ui_text(dir.name);
    }
    ui_put('\n');
    VolumeRequest item = {.parent = folder, .id = page};
    while (rows < PER_PAGE) {
        u16 status = volume_on(device, V2_NEXT, &item);
        if (status == DN_MISSING)
            break;
        if (status)
            return status;
        shown[rows++] = item.id;
        ui_number(rows);
        ui_text("  ");
        ui_text(item.name);
        if (item.kind == V2_DIRECTORY) {
            ui_line(" /");
        } else {
            ui_put(' ');
            tool_number(item.bytes);
            ui_line(" Б");
        }
    }
    if (!rows)
        ui_line("Файлов на этой странице нет.");
    return DN_OK;
}

static u16 resolve(const char *name, VolumeRequest *r)
{
    u8 index = name[0] - '1';
    r->parent = folder;
    if (index < rows && !name[1]) {
        r->id = shown[index];
        return volume_on(device, V2_GET, r);
    }
    if (!tool_name(name, r->name))
        return DN_INVALID;
    return volume_on(device, V2_FIND, r);
}

static u16 open(const char *name)
{
    VolumeRequest r;
    u16 status = resolve(name, &r);
    if (status)
        return status;
    if (r.kind == V2_DIRECTORY) {
        folder = r.id;
        page = 0;
        return show();
    }
    EditorOpen args = {.id = r.id, .parent = folder, .from_browser = 1, .device = device};
    return module_call(MOD_EDITOR, TOOL_OPEN, &args);
}

static u16 begin_transfer(const BrowserTransfer *request)
{
    if (request->source.kind != V2_FILE)
        return DN_INVALID;
    copy.source = request->source.id;
    copy.destination = request->destination;
    copy.device = request->source.device;
    copy.serial = request->source.serial;
    copy.bytes = request->source.bytes;
    copy.expected = request->source.crc;
    copy.moved = 0;
    copy.crc = CRC_START;
    text_copy(copy.target, request->name, sizeof(copy.target));
    VolumeRequest dest = {.parent = request->parent, .bytes = copy.bytes, .flags = request->flags};
    text_copy(dest.name, request->name, sizeof(dest.name));
    return volume_on(copy.destination, V2_BEGIN, &dest);
}

static u16 start_copy(const char *source, const char *target)
{
    BrowserTransfer request = {.parent = device == DATA_VOLUME ? folder : 0};
    u16 status = resolve(source, &request.source);
    if (status)
        return status;
    if (!tool_name(target, request.name))
        return DN_INVALID;
    status = begin_transfer(&request);
    if (!status) {
        tool_mode = TOOL_COPY;
        ui_operation("КОПИЯ", copy.target, DN_BUSY);
        ui_line("Копирование. АР2 отменяет.");
    }
    return status;
}

static u16 copy_step(u8 manual)
{
    u16 status;
    if (copy.moved == copy.bytes) {
        status = copy.crc == copy.expected ? volume_end(copy.destination, V2_PUBLISH) : DN_CRC;
        if (!status && !manual) {
            ui_text("Скопировано ");
            ui_line(copy.target);
        }
    } else {
        Block *buffer = &abi_mailbox.buffer;
        u32 remaining = copy.bytes - copy.moved;
        u16 size = remaining < SECTOR_BYTES ? (u16)remaining : SECTOR_BYTES;
        VolumeRequest r = {.id = copy.source, .offset = copy.moved, .count = size, .buffer = buffer};
        status = volume_on(copy.device, V2_READ, &r);
        if (!status)
            status = r.count == size && r.serial == copy.serial ? volume_on(copy.destination, V2_WRITE, &r) : DN_STALE;
        if (!status) {
            copy.crc = crc16(copy.crc, buffer, size);
            copy.moved += size;
            return manual ? DN_BUSY : DN_OK;
        }
    }
    if (status)
        volume_end(copy.destination, V2_CANCEL);
    ui_operation("КОПИЯ", copy.target, status);
    if (!manual)
        tool_mode = TOOL_BROWSE;
    return status ? status : manual ? DN_DONE : DN_OK;
}

static u16 edit_request(u8 op, const char *name, const char *target)
{
    if (device != DATA_VOLUME)
        return DN_READ_ONLY;
    VolumeRequest r;
    u16 status = resolve(name, &r);
    if (status)
        return status;
    change = r;
    ui_role(UI_QUESTION);
    ui_text(op == CONFIRM_REMOVE ? "Удалить " : "Переименовать ");
    ui_text(r.name);
    if (op == CONFIRM_RENAME) {
        if (!tool_name(target, change.name))
            return DN_INVALID;
        ui_text(" в ");
        ui_text(change.name);
    }
    ui_line("? Введите да или нет.");
    ui_role(UI_REPLY);
    confirmation = op;
    return DN_OK;
}

static u16 line(const char *s)
{
    if (tool_mode == TOOL_COPY)
        return DN_BUSY;
    if (confirmation) {
        u8 choice = confirmation;
        u8 response = reply_text(s);
        if (response == REPLY_NO) {
            confirmation = 0;
            ui_line("Отменено.");
            return DN_OK;
        }
        if (response != REPLY_YES) {
            ui_line("Ответьте да или нет.");
            return DN_OK;
        }
        confirmation = 0;
        VolumeRequest request = change;
        u16 status = volume_call(choice == CONFIRM_REMOVE ? V2_REMOVE : V2_RENAME, &request);
        if (!status)
            ui_line(choice == CONFIRM_REMOVE ? "Удалено." : "Переименовано.");
        return status;
    }
    const char *arg;
    if (tool_arg(s, "помощь")) {
        help();
    } else if (tool_arg(s, "диски")) {
        disks();
    } else if (tool_word(s, "данные") || tool_word(s, "диск 0") || tool_word(s, "диск 1")) {
        u8 next = tool_arg(s, "данные") ? DATA_VOLUME : tool_word(s, "диск 0") ? FD0_VOLUME : FD1_VOLUME;
        u16 status = next == DATA_VOLUME ? volume_call(V2_MOUNT, 0) : fs_mount(next);
        if (status)
            return status;
        device = next;
        folder = page = 0;
        return show();
    } else if (tool_arg(s, "дальше")) {
        if (rows == PER_PAGE)
            page = shown[rows - 1];
        return show();
    } else if (tool_arg(s, "сначала")) {
        page = 0;
        return show();
    } else if (tool_arg(s, "назад")) {
        if (!folder)
            return DN_MISSING;
        VolumeRequest r = {.id = folder};
        u16 status = volume_on(device, V2_GET, &r);
        if (status)
            return status;
        folder = r.parent;
        page = 0;
        return show();
    } else if ((arg = tool_arg(s, "открой")) || (s[0] >= '1' && s[0] <= '6' && !s[1] && (arg = s))) {
        return open(arg);
    } else if (tool_arg(s, "новый")) {
        if (device != DATA_VOLUME)
            return DN_READ_ONLY;
        EditorOpen args = {.parent = folder, .from_browser = 1};
        return module_call(MOD_EDITOR, TOOL_OPEN, &args);
    } else if ((arg = tool_arg(s, "папка"))) {
        if (device != DATA_VOLUME)
            return DN_READ_ONLY;
        VolumeRequest r = {.parent = folder};
        if (!tool_name(arg, r.name))
            return DN_INVALID;
        u16 status = volume_call(V2_MKDIR, &r);
        if (!status)
            ui_line("Папка создана.");
        return status;
    } else if ((arg = tool_arg(s, "удали"))) {
        return edit_request(CONFIRM_REMOVE, arg, 0);
    } else {
        u8 copying = (arg = tool_arg(s, "копируй")) != 0;
        if (!copying)
            arg = tool_arg(s, "переименуй");
        char name[NAME_CAP];
        const char *target = arg ? tool_name(arg, name) : 0;
        if (!target || !*target) {
            ui_line("Укажите действие. Список: помощь.");
            return DN_OK;
        }
        return copying ? start_copy(name, target) : edit_request(CONFIRM_RENAME, name, target);
    }
    return DN_OK;
}

static u16 limit(i16 value, u16 low, u16 high)
{
    if (value < (i16)low)
        return low;
    return value > (i16)high ? high : (u16)value;
}

static u16 mouse(void)
{
    if (!system_mouse || (++mouse_pace & 31) || confirmation)
        return DN_OK;
    MousePacket packet;
    if (!mouse_read(&packet))
        return DN_OK;
    u8 pressed = packet.buttons & ~mouse_buttons;
    mouse_buttons = packet.buttons;
    if (!packet.x && !packet.y && !pressed)
        return DN_OK;
    mouse_x = limit(mouse_x - mouse_delta(packet.x), 3, 412);
    mouse_y = limit(mouse_y - mouse_delta(packet.y), UI_TEXT_TOP, UI_TEXT_TOP + TEXT_ROWS * UI_ROW_SCANS - 1);
    if (ui_journal_open())
        return DN_OK;
    ui_pointer(mouse_x, mouse_y, 1);
    if (pressed & 0100) {
        if (folder)
            return line("назад");
        ui_pointer(0, 0, 0);
        tool_mode = TOOL_NONE;
        ui_line("Диалог открыт.");
    } else if ((pressed & 040) && mouse_x >= 16 && mouse_x < 390) {
        u16 row_number = (mouse_y - UI_TEXT_TOP) / UI_ROW_SCANS;
        if (row_number >= TEXT_ROWS)
            return DN_OK;
        u8 digit = ui_list_digit(row_number);
        if ((u8)(digit - '1') < rows) {
            char index[2] = {digit, 0};
            return open(index);
        }
    }
    return DN_OK;
}

u16 module_main(u16 op, void *arg)
{
    if (op == TOOL_TRANSFER_BEGIN)
        return begin_transfer(arg);
    if (op == TOOL_TRANSFER_STEP)
        return copy_step(1);
    if (op == TOOL_TRANSFER_CANCEL)
        return volume_end(copy.destination, V2_CANCEL);
    u16 status = DN_OK;
    if (op == TOOL_OPEN) {
        status = volume_call(V2_MOUNT, 0);
        if (status)
            return status;
        tool_mode = TOOL_BROWSE;
        confirmation = 0;
        device = DATA_VOLUME;
        folder = page = 0;
        disks();
        status = show();
    } else if (op == TOOL_LINE) {
        status = line(arg);
    } else if (op == TOOL_TICK) {
        status = tool_mode == TOOL_COPY ? copy_step(0) : mouse();
    } else if (op == TOOL_ESCAPE) {
        if (tool_mode == TOOL_COPY) {
            volume_end(copy.destination, V2_CANCEL);
            ui_operation("КОПИЯ", copy.target, DN_CANCELLED);
            tool_mode = TOOL_BROWSE;
            ui_line("Копирование отменено.");
        } else if (confirmation) {
            confirmation = 0;
            ui_line("Отменено.");
        } else {
            ui_pointer(0, 0, 0);
            tool_mode = TOOL_NONE;
            ui_line("Диалог открыт.");
        }
    } else if (op == TOOL_REFRESH) {
        status = show();
    } else if (op == TOOL_KEY && rows && !confirmation && tool_mode == TOOL_BROWSE) {
        if ((u16)arg == KEY_ENTER) {
            char index[2] = {(char)('1' + focus), 0};
            status = open(index);
        } else if ((u16)arg == KEY_UP) {
            focus = focus ? focus - 1 : rows - 1;
        } else {
            focus = focus + 1 < rows ? focus + 1 : 0;
        }
        if ((u16)arg != KEY_ENTER) {
            ui_text("Выбран номер ");
            ui_number(focus + 1);
            ui_put('\n');
        }
    }
    if (status)
        dialog_report(status);
    return status;
}
