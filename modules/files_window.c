#include "tools_ui.h"
#include "abi.h"
#include "fs_layout.h"
#include "tree_copy.h"
#include "window.h"

#include "file_panel.h"

typedef struct {
    Item items[PAGE_ROWS];
    u32 free;
    u16 folder, after, error;
    u8 device, focus, count, more, writable;
    char name[NAME_CAP];
} Panel;

static Panel panels[2];
static BrowserTransfer request;
static u16 target_id, target_crc, volume_status[V2_DRIVES];
static u8 active, copying, pending, previous_row;
static char input[NAME_CAP];
static const char *message;

static u16 next(const Panel *panel, u16 after, Item *item)
{
    VolumeRequest r = {.parent = panel->folder, .id = after};
    u16 status = volume_on(panel->device, V2_NEXT, &r);
    if (!status) {
        item->id = r.id;
        item->bytes = r.bytes;
        item->kind = r.kind;
        text_copy(item->name, r.name, sizeof(item->name));
    }
    return status;
}

static void entries(Panel *panel)
{
    u16 after = panel->after;
    panel->count = panel->more = 0;
    if (panel->error)
        return;
    while (panel->count < PAGE_ROWS) {
        Item item;
        u16 status = next(panel, after, &item);
        if (status == DN_MISSING)
            break;
        if (status) {
            panel->error = status;
            break;
        }
        after = item.id;
        panel->items[panel->count++] = item;
    }
    if (panel->count == PAGE_ROWS) {
        Item extra;
        panel->more = !next(panel, after, &extra);
    }
    if (panel->focus >= panel->count)
        panel->focus = panel->count ? panel->count - 1 : 0;
}

static __attribute__((noinline)) void root(Panel *panel)
{
    /* The mailbox is shared scratch only for this synchronous request. */
    _Static_assert((PAGE_ROWS + 1) * sizeof(Item) <= SECTOR_BYTES, "panel fits sector");
    VolumeRequest r = {.buffer = abi_mailbox.buffer.bytes, .count = (PAGE_ROWS + 1) * sizeof(Item)};
    panel->error = volume_on(panel->device, V2_PANEL, &r);
    panel->more = !panel->error && r.count > PAGE_ROWS;
    panel->count = panel->error ? 0 : panel->more ? PAGE_ROWS : r.count;
    memcpy(panel->items, abi_mailbox.buffer.bytes, panel->count * sizeof(Item));
    if (panel->focus >= panel->count)
        panel->focus = panel->count ? panel->count - 1 : 0;
    panel->free = r.offset;
    panel->writable = !panel->error && r.flags;
}

static void load(Panel *panel, u8 refresh_space)
{
    panel->name[0] = 0;
    VolumeRequest r = {.id = panel->folder};
    panel->error = volume_status[panel->device];
    /* Navigating within a mounted volume does not change its allocation. */
    if (refresh_space && !panel->error && !panel->folder && !panel->after) {
        root(panel);
        return;
    }
    if (refresh_space) {
        if (!panel->error)
            panel->error = volume_on(panel->device, V2_INFO, &r);
        panel->free = panel->error ? 0 : r.offset;
        panel->writable = !panel->error && r.flags;
    }
    if (!panel->error && panel->folder) {
        panel->error = volume_on(panel->device, V2_GET, &r);
        if (panel->error == DN_MISSING) {
            panel->folder = panel->after = panel->focus = panel->error = 0;
        } else if (!panel->error) {
            text_copy(panel->name, r.name, sizeof(panel->name));
        }
    }
    entries(panel);
    if (!panel->count && panel->after && !panel->error) {
        panel->after = 0;
        entries(panel);
    }
}

static void refresh(void)
{
    VolumeRequest request;
    for (u8 device = 0; device < V2_DRIVES; ++device)
        if (panels[0].device == device || panels[1].device == device)
            volume_status[device] = volume_on(device, V2_MOUNT, &request);
    load(&panels[0], 1);
    load(&panels[1], 1);
}

static void number(char *out, u8 width, u32 value)
{
    do {
        u32 quotient = value / 10;
        out[--width] = '0' + (u8)(value - quotient * 10);
        value = quotient;
    } while (width && value);
}

static void label(char *out, const char *s)
{
    memcpy(out, s, text_length(s));
}

static void panel_row(const Panel *p, u8 which, u8 row, char *out)
{
    static const char *const device[] = {"IDE/CF", "Диск 0 (FD0)", "Диск 1 (FD1)", "Том D", "Том E", "Том F"};
    if (row == 2) {
        out[0] = (which == active) ? '>' : ' ';
        label(out + 2, device[p->device]);
        if (!p->error)
            label(out + 16, p->writable ? "запись" : "только чтение");
    } else if (row == 3) {
        out[0] = '/';
        label(out + 1, p->name);
        if (!p->error) {
            label(out + 10, "своб.");
            number(out + 15, 9, p->free >> 1);
            label(out + 25, "КиБ");
        }
    } else if (row == 4) {
        label(out + 2, "ИМЯ              РАЗМЕР, Б");
    } else if (row >= FIRST_ROW && row < FIRST_ROW + PAGE_ROWS) {
        u8 i = row - FIRST_ROW;
        if (p->error && !i) {
            label(out + 1, p->error == DN_NO_MEDIA ? "Нет носителя" : "Ошибка чтения тома");
        } else if (i < p->count) {
            const Item *item = &p->items[i];
            out[0] = i == p->focus && which == active ? '>' : ' ';
            label(out + 2, item->name);
            if (item->kind == V2_DIRECTORY) {
                label(out + 21, "[папка]");
            } else {
                number(out + 19, 10, item->bytes);
            }
        } else if (!p->count && !i) {
            label(out + 1, "Пусто");
        }
    } else if (row == 19) {
        if (p->after)
            label(out + 2, "[< Ранее]");
        if (p->more)
            label(out + 17, "[Далее >]");
    }
}

static void draw(void)
{
    /* A local focus move leaves the directory, space figures and hints intact. */
    u8 focus = panels[active].focus + FIRST_ROW;
    for (u8 row = 2; row <= 19; ++row) {
        if (previous_row && row != 2 && row != previous_row && row != focus)
            continue;
        char line[WINDOW_INSIDE + 1];
        memset(line, ' ', WINDOW_INSIDE);
        line[PANEL_WIDTH] = '|';
        line[WINDOW_INSIDE] = 0;
        panel_row(&panels[0], 0, row, line);
        panel_row(&panels[1], 1, row, line + PANEL_WIDTH + 1);
        u8 selected = panels[active].count && row == focus;
        window_row(row, line, selected ? UI_QUESTION : row == 2 || row == 4 || row == 19 ? UI_COMMAND : UI_REPLY, -1);
    }
    if (previous_row) {
        previous_row = 0;
        return;
    }
    FileFooter footer = {.pending = pending, .copying = copying};
    text_copy(footer.input, input, NAME_CAP);
    text_copy(footer.message, pending ? request.name : message ? message : "", sizeof(footer.message));
    module_call(MOD_WINDOW, WIN_FILES_FOOTER, &footer);
}

static u16 directory(Panel *p, u16 folder)
{
    p->folder = folder;
    p->after = p->focus = 0;
    load(p, 0);
    return p->error ? p->error : DN_BUSY;
}

static u16 page(Panel *p, u8 forward)
{
    if (forward) {
        if (p->focus + 1 < p->count)
            ++p->focus;
        else if (p->more) {
            p->after = p->items[p->count - 1].id;
            p->focus = 0;
            entries(p);
        }
    } else if (p->focus) {
        --p->focus;
    } else if (p->after) {
        u16 id = 0, previous = 0, start = 0;
        u8 count = 0;
        Item item;
        while (id < p->after && !next(p, id, &item)) {
            id = item.id;
            if (++count == PAGE_ROWS) {
                previous = start;
                start = id;
                count = 0;
            }
        }
        p->after = previous;
        p->focus = PAGE_ROWS - 1;
        entries(p);
    }
    return DN_BUSY;
}

static u16 capture(const Panel *p, BrowserTransfer *out)
{
    if (p->error || !p->count)
        return p->error ? p->error : DN_MISSING;
    const Item *item = &p->items[p->focus];
    memset(out, 0, sizeof(*out));
    text_copy(out->name, item->name, sizeof(out->name));
    out->parent = p->folder;
    out->source.id = item->id;
    u16 status = volume_on(p->device, V2_GET, &out->source);
    if (!status && !text_equal(out->source.name, out->name))
        status = DN_STALE;
    return status;
}

static u16 checked(const BrowserTransfer *data)
{
    VolumeRequest live = { .id = data->source.id };
    u16 status = volume_on(data->source.device, V2_GET, &live);
    if (!status && (live.serial != data->source.serial || live.crc != data->source.crc ||
                    live.bytes != data->source.bytes ||
                    live.parent != data->source.parent || !text_equal(live.name, data->source.name)))
        status = DN_STALE;
    return status;
}

static u16 copy(const BrowserTransfer *data)
{
    u8 tree = data->source.kind == V2_DIRECTORY;
    u16 status = module_call(tree ? MOD_TREE : MOD_TOOLS,
                             tree ? TREE_BEGIN : TOOL_TRANSFER_BEGIN, (void *)data);
    if (!status) {
        copying = tree ? 2 : 1;
        return DN_BUSY;
    }
    return status;
}

static u16 change(const BrowserTransfer *data, const char *name, u8 remove)
{
    u16 status = checked(data);
    if (status)
        return status;
    VolumeRequest r = {.id = data->source.id};
    text_copy(r.name, name, sizeof(r.name));
    return volume_on(data->source.device, remove ? V2_REMOVE : V2_RENAME, &r);
}

static u16 result(u16 status, const char *success)
{
    refresh();
    message = success;
    return status ? status : DN_BUSY;
}

static u16 operate(Panel *p, u8 action, WindowEvent *event)
{
    u16 status;
    if (action == MAKE_DIR) {
        if (p->error || !p->writable)
            return p->error ? p->error : DN_READ_ONLY;
        input[0] = 0;
        pending = action;
        return DN_BUSY;
    }
    BrowserTransfer data;
    status = capture(p, &data);
    if (status)
        return status;
    if (action == VIEW || action == EDIT_TEXT || action == EXECUTE) {
        if (data.source.kind == V2_DIRECTORY)
            return action == EXECUTE ? DN_UNSUPPORTED : directory(p, data.source.id);
        event->file = (WindowFile){.id = data.source.id, .parent = p->folder, .device = p->device,
                                   .view = action == VIEW && event->key != KEY_ENTER};
        const char *extension = data.name;
        while (*extension && *extension != '.')
            ++extension;
        if (action == EXECUTE || (event->key == KEY_ENTER &&
            (text_equal(extension, ".DNX") || text_equal(extension, ".DNA"))))
            event->next = WINDOW_EXEC;
        else
            event->next = action == VIEW && bitmap_name(data.name) ? WINDOW_BITMAP : WINDOW_TEXT;
        return DN_OK;
    }
    if (action == RENAME_FILE || action == DELETE_FILE) {
        if (!p->writable)
            return DN_READ_ONLY;
        request = data;
        input[0] = 0;
        pending = action;
        return DN_BUSY;
    }
    const Panel *other = &panels[active ^ 1];
    if (other->error)
        return other->error;
    if (!other->writable)
        return DN_READ_ONLY;
    if (p->device == other->device && p->folder == other->folder)
        return DN_INVALID;
    data.parent = other->folder;
    data.destination = other->device;
    if (action == MOVE_FILE) {
        if (p->device != other->device)
            return DN_READ_ONLY;
        status = checked(&data);
        VolumeRequest destination = {.id = data.source.id, .parent = other->folder};
        if (!status)
            status = volume_on(p->device, V2_MOVE, &destination);
        return result(status, "Перемещено.");
    }
    VolumeRequest existing = { .parent = other->folder };
    text_copy(existing.name, data.name, sizeof(existing.name));
    status = volume_on(data.destination, V2_FIND, &existing);
    if (status == DN_MISSING)
        return copy(&data);
    if (status || existing.kind != V2_FILE || data.source.kind == V2_DIRECTORY)
        return status ? status : DN_EXISTS;
    request = data;
    pending = COPY_FILE;
    target_id = existing.id;
    target_crc = existing.crc;
    return DN_BUSY;
}

static u16 prompt(Panel *p, u8 key)
{
    u8 action = pending;
    if (key == KEY_ESCAPE || ((action == COPY_FILE || action == DELETE_FILE) && key == '2')) {
        pending = 0;
        return DN_BUSY;
    }
    BrowserTransfer data = request;
    if (action == COPY_FILE || action == DELETE_FILE) {
        if (key != KEY_ENTER && key != '1')
            return DN_OK;
        pending = 0;
        if (action == DELETE_FILE)
            return result(change(&data, data.name, 1), "Удалено.");
        VolumeRequest existing = { .parent = data.parent };
        text_copy(existing.name, data.name, sizeof(existing.name));
        if (volume_on(data.destination, V2_FIND, &existing) || existing.id != target_id || existing.crc != target_crc)
            return DN_STALE;
        u16 status = checked(&data);
        data.flags = V2_REPLACE;
        return status ? status : copy(&data);
    }
    if (key == KEY_ENTER) {
        char name[NAME_CAP];
        const char *end = tool_name(input, name);
        if (!end || *end)
            return DN_NAME_LIMIT;
        pending = 0;
        if (action == RENAME_FILE)
            return result(change(&data, name, 0), "Переименовано.");
        VolumeRequest r = { .parent = p->folder };
        text_copy(r.name, name, sizeof(r.name));
        return result(volume_on(p->device, V2_MKDIR, &r), "Каталог создан.");
    }
    u8 n = text_length(input);
    if (key == KEY_BACKSPACE && n)
        input[n - 1] = 0;
    else if (key > ' ' && n < sizeof(input) - 1) {
        input[n] = key;
        input[n + 1] = 0;
    } else {
        return DN_OK;
    }
    return DN_BUSY;
}

static u8 click(const WindowEvent *e)
{
    if (e->row == WINDOW_ACTIONS && pending == COPY_FILE)
        return e->col < 22 ? '1' : '2';
    if (e->row == WINDOW_ACTIONS && pending == DELETE_FILE)
        return e->col < 17 ? '1' : '2';
    if (pending)
        return KEY_NONE;
    if (e->row == 2)
        return e->col <= PANEL_WIDTH + 1 ? '1' : '2';
    if (e->row == 19) {
        active = e->col > PANEL_WIDTH + 1;
        Panel *p = &panels[active];
        if (e->col - active * (PANEL_WIDTH + 1) < 15) {
            if (p->after) { p->focus = 0; return KEY_UP; }
        } else if (p->more) {
            p->focus = p->count - 1;
            return KEY_DOWN;
        }
        return KEY_HOME;
    }
    if (e->row == 21 && e->col >= 45) return ' ';
    if (e->row == 22)
        return e->col < 14 ? VIEW : e->col < 25 ? EDIT_TEXT : e->col < 36 ? COPY_FILE : MOVE_FILE;
    if (e->row == WINDOW_ACTIONS)
        return e->col < 10 ? RENAME_FILE : e->col < 23 ? DELETE_FILE : e->col < 33 ? MAKE_DIR : EXECUTE;
    if (e->row >= FIRST_ROW && e->row < FIRST_ROW + PAGE_ROWS) {
        u8 was_active = active;
        active = e->col > PANEL_WIDTH + 1;
        Panel *p = &panels[active];
        u8 row = e->row - FIRST_ROW;
        if (row < p->count) {
            if (active == was_active && row == p->focus) return KEY_ENTER;
            p->focus = row;
        }
        return KEY_HOME;
    }
    return KEY_NONE;
}

static u16 step(WindowEvent *e)
{
    if (copying) {
        u8 tree = copying == 2;
        u8 module = tree ? MOD_TREE : MOD_TOOLS;
        u16 status = e->key == KEY_ESCAPE ? DN_CANCELLED :
                     module_call(module, tree ? TREE_STEP : TOOL_TRANSFER_STEP, 0);
        if (status == DN_BUSY)
            return DN_OK;
        if (status == DN_CANCELLED)
            module_call(module, tree ? TREE_CANCEL : TOOL_TRANSFER_CANCEL, 0);
        if (tree)
            module_drop(MOD_TREE);
        copying = 0;
        return result(status == DN_DONE || status == DN_CANCELLED ? DN_OK : status,
                      status == DN_DONE ? "Скопировано." : "Копирование прервано.");
    }
    u8 key = e->key;
    if (e->button & 040)
        key = click(e);
    else if ((e->button & 0100) && !pending)
        key = KEY_BACKSPACE;
    Panel *p = &panels[active];
    if (!key)
        return DN_OK;
    if (pending)
        return prompt(p, key);
    if (window_active == WIN_MANUAL && !message && !e->button &&
        (key == KEY_TAB || key == KEY_LEFT || key == KEY_RIGHT ||
         (key == KEY_UP && p->focus) || (key == KEY_DOWN && p->focus + 1 < p->count)))
        previous_row = FIRST_ROW + p->focus;
    message = 0;
    switch (key) {
    case KEY_ESCAPE: return DN_DONE;
    case ' ': e->next = WINDOW_SEARCH; return DN_OK;
    case KEY_TAB: active ^= 1; return DN_BUSY;
    case KEY_LEFT: active = 0; return DN_BUSY;
    case KEY_RIGHT: active = 1; return DN_BUSY;
    case KEY_UP: return page(p, 0);
    case KEY_DOWN: return page(p, 1);
    case KEY_HOME:
        if (!e->button) p->focus = 0;
        return DN_BUSY;
    case KEY_END:
        if (p->count) p->focus = p->count - 1;
        return DN_BUSY;
    case KEY_BACKSPACE:
        if (p->folder) {
            VolumeRequest r = { .id = p->folder };
            u16 status = volume_on(p->device, V2_GET, &r);
            if (status) return status;
            status = directory(p, r.parent);
            for (u8 i = 0; i < p->count; ++i)
                if (p->items[i].id == r.id) p->focus = i;
            return status;
        }
        return DN_OK;
    case '1': case '2':
        active = key - '1';
        p = &panels[active];
        if (++p->device >= VOLUME_COUNT) {
            u16 n=module_call(MOD_DISK_PART,PART_COUNT,0);
            if(n>V2_DRIVES||p->device>=n)p->device=PRIMARY;
        }
        p->after = p->folder = p->focus = 0;
        refresh();
        return DN_BUSY;
    case KEY_ENTER: e->key = KEY_ENTER; return operate(p, VIEW, e);
    case VIEW: case EDIT_TEXT: case COPY_FILE: case MOVE_FILE:
    case RENAME_FILE: case DELETE_FILE: case MAKE_DIR: case EXECUTE: return operate(p, key, e);
    }
    return DN_OK;
}

static u16 select_name(Panel *panel, const char *name)
{
    for (u8 i = 0; i < panel->count; ++i) {
        if (text_equal(name, panel->items[i].name)) {
            panel->focus = i;
            return DN_OK;
        }
    }
    u16 after = 0, page = 0;
    u8 row = 0;
    Item item;
    u16 status;
    while (!(status = next(panel, after, &item))) {
        if (text_equal(name, item.name)) {
            panel->after = page;
            panel->focus = row;
            entries(panel);
            return DN_OK;
        }
        after = item.id;
        if (++row == PAGE_ROWS) {
            row = 0;
            page = after;
        }
    }
    return status;
}

static u16 command(const WindowFileAction *request)
{
    if (request->reply && !pending && !copying)
        return DN_UNHANDLED;
    if (!request->reply && (pending || copying))
        return DN_BUSY;
    Panel *panel = &panels[active];
    if (request->select_volume) {
        panel->device = request->select_volume - 1;
        panel->after = panel->folder = panel->focus = 0;
        refresh();
        return DN_BUSY;
    }
    if (request->target) {
        u16 status = select_name(panel, request->target);
        if (status)
            return status;
    }
    if (request->key == KEY_HOME) return DN_BUSY;
    request->event->key = request->key;
    u16 status = step(request->event);
    if (status == DN_BUSY && request->argument && (pending == RENAME_FILE || pending == MAKE_DIR)) {
        text_copy(input, request->argument, sizeof(input));
        return prompt(panel, KEY_ENTER);
    }
    return status;
}

static u16 locate(const WindowFile *file, u8 first)
{
    if (pending || copying)
        return DN_BUSY;
    active = 0;
    Panel *p = &panels[0];
    p->device = file ? file->device : PRIMARY;
    u8 reveal = file && file->view == WINDOW_REVEAL;
    p->folder = file ? reveal ? file->parent : file->id : 0;
    p->focus = p->after = 0;
    if (first) {
        panels[1].device = FD0_VOLUME;
        refresh();
    } else {
        volume_status[p->device] = volume_end(p->device,V2_MOUNT);
        load(p, 1);
    }
    if (reveal && !p->error) {
        VolumeRequest r = {.id = file->id};
        u16 status = volume_on(p->device, V2_GET, &r);
        if (status || r.parent != p->folder || r.kind != V2_FILE) return DN_STALE;
        return select_name(p, r.name);
    }
    return file ? p->error : DN_OK;
}

u16 module_main(u16 op, void *arg)
{
    switch (op) {
    case WIN_OPEN: return locate(arg, 1);
    case WIN_SUSPEND: return pending || copying ? DN_BUSY : DN_OK;
    case WIN_LOCATION: return locate(arg, 0);
    case WIN_RESUME: refresh(); break;
    case WIN_DRAW: draw(); break;
    case WIN_EVENT: return step(arg);
    case WIN_FILE_ACTION: return command(arg);
    case WIN_RELEASE:
        if (copying == 2) {
            module_call(MOD_TREE, TREE_CANCEL, 0);
            module_drop(MOD_TREE);
        } else if (copying)
            module_call(MOD_TOOLS, TOOL_TRANSFER_CANCEL, 0);
        module_drop(MOD_TOOLS);
        break;
    }
    return DN_OK;
}
