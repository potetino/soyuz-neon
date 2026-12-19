#include "abi.h"
#include "banks.h"
#include "tools_ui.h"
#include "language.h"
#include "editor_buffer.h"
#include "window.h"

#define TEXT_LIMIT 4096

enum Question { ASK_NONE, ASK_DISCARD, ASK_REPLACE };

static BankRef text_bank;
static u16 size, current, parent, file_id, old_crc;
static u16 target_id, target_crc;
static char filename[NAME_CAP], target[NAME_CAP];
static u8 dirty, from_browser, question, windowed, target_device;

static u16 text_read(u16 off, void *bytes, u16 n)
{
    BankRef bank = text_bank;
    return bank_read(EDITOR_OWNER, &bank, off, bytes, n);
}

static u16 text_write(u16 off, const void *bytes, u16 n)
{
    BankRef bank = text_bank;
    return bank_write(EDITOR_OWNER, &bank, off, bytes, n);
}

static u16 bounds(u16 line, u16 *start, u16 *end)
{
    u16 index = 1, first = 0;
    for (u16 off = 0; off < size;) {
        char sample[64];
        u16 n = size - off;
        if (n > sizeof(sample))
            n = sizeof(sample);
        u16 status = text_read(off, sample, n);
        if (status)
            return status;
        keyboard_sample();
        for (u16 i = 0; i < n; ++i)
            if (sample[i] == '\n') {
                if (index == line) {
                    *start = first;
                    *end = off + i;
                    return DN_OK;
                }
                ++index;
                first = off + i + 1;
            }
        off += n;
    }
    if (index != line)
        return DN_MISSING;
    *start = first;
    *end = size;
    return DN_OK;
}

static u16 display(void)
{
    u16 start, end;
    u16 status = bounds(current, &start, &end);
    if (status)
        return status;
    ui_text(filename[0] ? filename : "Новый текст");
    if (dirty)
        ui_text(" *");
    ui_text("  Строка ");
    ui_number(current);
    ui_put('\n');
    char sample[LINE_MAX];
    u16 n = end - start;
    if (n > sizeof(sample))
        n = sizeof(sample);
    status = text_read(start, sample, n);
    if (!status) {
        ui_text("  ");
        ui_write(sample, n);
        if (n < end - start)
            ui_text("...");
        ui_put('\n');
    }
    return status;
}

static void help(void)
{
    ui_line("Стрелки: выбрать строку.");
    ui_line("Вставь текст | замени текст");
    ui_line("Удали | строка НОМЕР");
    ui_line("Сохрани | сохрани как ИМЯ");
    ui_line("Назад или АР2: выход.");
}

static u16 load(u16 id, u8 device)
{
    VolumeRequest r = {.id = id};
    u16 status = volume_on(device, V2_GET, &r);
    if (status)
        return status;
    if (r.kind != V2_FILE)
        return DN_INVALID;
    if (r.bytes > TEXT_LIMIT)
        return DN_TEXT_LIMIT;
    u16 length = (u16)r.bytes, sum = CRC_START;
    Block *payload = &abi_mailbox.buffer;
    u8 cr = 0;
    text_copy(filename, r.name, sizeof(filename));
    old_crc = r.crc;
    parent = r.parent;
    file_id = id;
    target_device = device;
    for (u16 off = 0; off < length;) {
        r.buffer = payload;
        r.offset = off;
        r.count = length - off < SECTOR_BYTES ? length - off : SECTOR_BYTES;
        status = volume_on(device, V2_READ, &r);
        if (status || !r.count)
            return status ? status : DN_IO;
        sum = crc16(sum, payload, r.count);
        u16 output = 0;
        for (u16 i = 0; i < r.count; ++i) {
            u8 c = payload->bytes[i];
            if (c < ' ' && c != '\r' && c != '\n' && c != '\t')
                return DN_FORMAT;
            if (c != '\n' || !cr)
                payload->bytes[output++] = c == '\r' ? '\n' : c;
            cr = c == '\r';
        }
        status = text_write(size, payload, output);
        if (status)
            return status;
        size += output;
        off += r.count;
    }
    return sum == old_crc ? DN_OK : DN_CRC;
}

static u16 open(const EditorOpen *args)
{
    windowed = 0;
    u16 status = args ? DN_OK : volume_call(V2_MOUNT, 0);
    if (status)
        return status;
    BankRef bank;
    status = bank_claim(EDITOR_OWNER, 1, &bank);
    if (status)
        return status;
    text_bank = bank;
    size = file_id = 0;
    filename[0] = dirty = question = 0;
    current = 1;
    parent = args ? args->parent : 0;
    target_device = args ? args->device : PRIMARY;
    from_browser = args && args->from_browser;
    if (args && args->id)
        status = load(args->id, args->device);
    if (status) {
        bank_release(EDITOR_OWNER, &bank);
        text_bank.serial = 0;
        return status;
    }
    ui_pointer(0, 0, 0);
    tool_mode = TOOL_EDIT;
    ui_line("Блокнот");
    help();
    return display();
}

static u16 edit(u16 off, u16 remove, const char *input, u16 length)
{
    if (length > TEXT_LIMIT - (size - remove))
        return DN_TEXT_LIMIT;
    if (length == remove && !length)
        return DN_OK;
    u16 tail = size - off - remove;
    BankRef bank = text_bank;
    u16 status = bank_copy(EDITOR_OWNER, &bank, off + length, &bank, off + remove, tail);
    if (!status && length)
        status = text_write(off, input, length);
    if (!status) {
        size = size - remove + length;
        dirty = 1;
    }
    return status;
}

static u16 change(const char *s, u16 mode)
{
    u16 start, end;
    u16 status = bounds(current, &start, &end);
    if (status)
        return status;
    if (mode == 1) {
        char line[LINE_MAX + 2];
        u16 n = text_length(s);
        memcpy(line, s, n);
        line[n++] = '\n';
        status = edit(start, 0, line, n);
    } else if (mode == 2) {
        status = edit(start, end - start + (end < size), 0, 0);
    } else {
        status = edit(start, end - start, s, text_length(s));
    }
    return status ? status : display();
}

static u16 save(const char *name, u8 approved)
{
    VolumeRequest r = {.parent = parent};
    text_copy(r.name, name, sizeof(r.name));
    u16 status = volume_on(target_device, V2_FIND, &r), replace = 0;
    if (!status) {
        if (r.kind != V2_FILE)
            return DN_EXISTS;
        if (file_id && r.id == file_id) {
            if (r.crc != old_crc)
                return DN_STALE;
        } else if (!approved) {
            text_copy(target, name, sizeof(target));
            target_id = r.id;
            target_crc = r.crc;
            question = ASK_REPLACE;
            if (windowed)
                return DN_CONFIRM;
            ui_text("Перезаписать ");
            ui_text(target);
            ui_line("? Введите да или нет.");
            return DN_OK;
        } else if (r.id != target_id || r.crc != target_crc) {
            return DN_STALE;
        }
        replace = V2_REPLACE;
    } else if (status != DN_MISSING || approved || (file_id && text_equal(name, filename))) {
        return status == DN_MISSING ? DN_STALE : status;
    }
    r.bytes = size;
    r.flags = replace;
    r.parent = parent;
    text_copy(r.name, name, sizeof(r.name));
    status = volume_on(target_device, V2_BEGIN, &r);
    if (status)
        return status;
    Block *block = &abi_mailbox.buffer;
    for (u16 off = 0; off < size && !status;) {
        r.count = size - off < SECTOR_BYTES ? size - off : SECTOR_BYTES;
        status = text_read(off, block, r.count);
        if (!status) {
            r.buffer = block;
            status = volume_on(target_device, V2_WRITE, &r);
        }
        off += r.count;
    }
    if (!status)
        status = volume_end(target_device, V2_PUBLISH);
    if (status) {
        volume_end(target_device, V2_CANCEL);
        return status;
    }
    status = volume_on(target_device, V2_FIND, &r);
    if (!status) {
        text_copy(filename, r.name, sizeof(filename));
        file_id = r.id;
        old_crc = r.crc;
        dirty = 0;
        ui_operation("БЛОКНОТ", filename, DN_OK);
        if (!windowed) {
            ui_text("Сохранено ");
            ui_line(filename);
        }
    }
    return status;
}

static void leave(void)
{
    BankRef bank = text_bank;
    bank_release(EDITOR_OWNER, &bank);
    text_bank.serial = 0;
    tool_mode = from_browser ? TOOL_BROWSE : TOOL_NONE;
    if (from_browser)
        module_call(MOD_TOOLS, TOOL_REFRESH, 0);
    else
        ui_line("Диалог открыт.");
}

static void back(void)
{
    if (question) {
        question = ASK_NONE;
        ui_line("Отменено.");
    } else if (dirty) {
        question = ASK_DISCARD;
        ui_line("Есть правки. Выйти без записи?");
        ui_line("Введите да или нет.");
    } else {
        leave();
    }
}

static u16 go(u16 which)
{
    u16 start, end;
    if (!which || bounds(which, &start, &end))
        return DN_MISSING;
    current = which;
    return display();
}

static u16 line(const char *s)
{
    if (question) {
        u8 response = reply_text(s);
        if (response == REPLY_NO) {
            question = ASK_NONE;
            return DN_OK;
        }
        if (response != REPLY_YES) {
            ui_line("Ответьте да или нет.");
            return DN_OK;
        }
        u8 answer = question;
        question = ASK_NONE;
        if (answer == ASK_REPLACE)
            return save(target, 1);
        leave();
        return DN_OK;
    }
    const char *args;
    if ((args = tool_arg(s, "вставь")))
        return change(args, 1);
    if ((args = tool_arg(s, "замени")))
        return change(args, 0);
    if (tool_word(s, "удали"))
        return change("", 2);
    if ((args = tool_arg(s, "сохрани как")) || (args = tool_arg(s, "сохрани"))) {
        char name[NAME_CAP];
        if (!*args)
            return filename[0] ? save(filename, 0) : DN_INVALID;
        return tool_name(args, name) ? save(name, 0) : DN_INVALID;
    }
    if ((args = tool_arg(s, "строка"))) {
        u16 n = 0;
        while (*args >= '0' && *args <= '9' && n < 1000)
            n = n * 10 + *args++ - '0';
        return *args ? DN_INVALID : go(n);
    }
    if (tool_arg(s, "назад")) {
        back();
        return DN_OK;
    }
    if (tool_arg(s, "помощь")) {
        help();
        return DN_OK;
    }
    return change(s, 1);
}

static void reset_buffer(u16 directory)
{
    size = file_id = dirty = question = 0;
    parent = directory;
    filename[0] = 0;
}

static u16 replace_buffer(const WindowFile *file)
{
    if (!file)
        return DN_INVALID;
    EditorInfo old = { .size = size, .parent = parent, .dirty = dirty };
    u16 previous_id = file_id, previous_crc = old_crc;
    u8 previous_device = target_device;
    text_copy(old.name, filename, sizeof(old.name));
    BankRef previous = text_bank, replacement;
    u16 status = bank_claim(EDITOR_OWNER, 1, &replacement);
    if (status)
        return status;
    text_bank = replacement;
    reset_buffer(file->parent);
    target_device = file->device;
    if (file->id)
        status = load(file->id, file->device);
    if (status) {
        bank_release(EDITOR_OWNER, &replacement);
        text_bank = previous;
        size = old.size;
        parent = old.parent;
        dirty = old.dirty;
        file_id = previous_id;
        old_crc = previous_crc;
        target_device = previous_device;
        text_copy(filename, old.name, sizeof(filename));
    } else if (previous.serial) {
        bank_release(EDITOR_OWNER, &previous);
    }
    return status;
}

static u16 buffer(u16 op, void *arg)
{
    switch (op) {
    case BUFFER_OPEN: {
        windowed = 1;
        WindowFile empty = { .device = WINDOW_DATA };
        const WindowFile *file = arg ? arg : &empty;
        VolumeRequest info;
        u16 status = volume_on(file->device, V2_MOUNT, &info);
        if (status && file->id)
            return status;
        return replace_buffer(file);
    }
    case BUFFER_REPLACE: return replace_buffer(arg);
    case BUFFER_RESET: reset_buffer((u16)arg); return DN_OK;
    case BUFFER_INFO: {
        EditorInfo *info = arg;
        info->size = size;
        info->parent = parent;
        info->dirty = dirty;
        info->device = target_device;
        info->untitled = !file_id;
        text_copy(info->name, filename, sizeof(info->name));
        return DN_OK;
    }
    case BUFFER_READ:
    case BUFFER_EDIT: {
        const EditorSpan *s = arg;
        if (s->offset > size || s->remove > size - s->offset)
            return DN_INVALID;
        if (op == BUFFER_EDIT)
            return edit(s->offset, s->remove, s->bytes, s->length);
        return s->length > size - s->offset ? DN_INVALID : text_read(s->offset, s->bytes, s->length);
    }
    case BUFFER_SAVE: {
        const EditorSave *request = arg;
        return save(request->name, request->confirmed);
    }
    case BUFFER_RELEASE: {
        BankRef bank = text_bank;
        if (!bank.serial)
            return DN_OK;
        text_bank.serial = 0;
        return bank_release(EDITOR_OWNER, &bank);
    }
    }
    return DN_INVALID;
}

u16 module_main(u16 op, void *arg)
{
    if (op >= BUFFER_OPEN)
        return buffer(op, arg);
    u16 status = DN_OK;
    if (op == TOOL_OPEN)
        return open(arg);
    if (op == TOOL_LINE)
        status = line(arg);
    else if (op == TOOL_ESCAPE)
        back();
    else if (op == TOOL_KEY && !question) {
        status = go((u16)arg == KEY_UP ? current - 1 : current + 1);
        if (status == DN_MISSING)
            status = DN_OK;
    }
    if (status)
        dialog_report(status);
    return status;
}
