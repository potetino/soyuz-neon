#include "editor_buffer.h"
#include "fs_layout.h"
#include "language.h"
#include "tools_ui.h"
#include "window.h"

#define TEXT_FIRST 4
#define TEXT_LINES 18
#define TEXT_WIDTH (WINDOW_INSIDE - 2)

enum EntryMode { ENTRY_NONE, ENTRY_OPEN, ENTRY_NAME, ENTRY_REPLACE, ENTRY_RESET };

static EditorInfo info;
static u16 caret, view_top, horizontal, starts[TEXT_LINES], ends[TEXT_LINES];
static u8 view, mode, exit_saved;
static char entered[NAME_CAP], name_to_replace[NAME_CAP];
static const char *message;

static u16 read(u16 offset, void *output, u16 length)
{
    EditorSpan span = { .bytes = output, .offset = offset, .length = length };
    return module_call(MOD_EDITOR, BUFFER_READ, &span);
}

static void update_info(void)
{
    EditorInfo snapshot;
    module_call(MOD_EDITOR, BUFFER_INFO, &snapshot);
    info = snapshot;
}

static u16 start_of_line(u16 off)
{
    while (off) {
        char sample[64];
        u16 n = off < sizeof(sample) ? off : sizeof(sample);
        if (read(off - n, sample, n))
            break;
        for (u16 i = n; i; --i)
            if (sample[i - 1] == '\n')
                return off - n + i;
        off -= n;
        keyboard_sample();
    }
    return 0;
}

static u16 end_of_line(u16 off)
{
    while (off < info.size) {
        char sample[64];
        u16 n = info.size - off < sizeof(sample) ? info.size - off : sizeof(sample);
        if (read(off, sample, n))
            break;
        for (u16 i = 0; i < n; ++i)
            if (sample[i] == '\n')
                return off + i;
        off += n;
        keyboard_sample();
    }
    return info.size;
}

static void reset_position(void)
{
    caret = view_top = horizontal = 0;
    mode = exit_saved = 0;
}

static void draw_actions(void)
{
    switch (mode) {
    case ENTRY_NAME:
    case ENTRY_OPEN: {
        char label[WINDOW_INSIDE + 1] = "Имя на CF v2: ";
        if (info.device) text_copy(label, info.device == FD0_VOLUME ? "Имя на FD0  : " : "Имя на FD1  : ", 15);
        text_copy(label + 14, entered, NAME_CAP);
        window_row(WINDOW_ACTIONS, label, UI_QUESTION, 14 + text_length(entered));
        window_row(WINDOW_MESSAGE, "ВК: подтвердить   АР2: отменить", UI_REPLY, -1);
        break;
    }
    case ENTRY_REPLACE:
        window_row(WINDOW_ACTIONS, "[1 Перезаписать]  [2 Отмена]", UI_QUESTION, -1);
        window_row(WINDOW_MESSAGE, name_to_replace, UI_REPLY, -1);
        break;
    case ENTRY_RESET:
        window_row(WINDOW_ACTIONS, "[1 Новый без сохранения]  [2 Отмена]", UI_QUESTION, -1);
        window_row(WINDOW_MESSAGE, "Текущий текст изменён.", UI_REPLY, -1);
        break;
    default:
        window_row(WINDOW_ACTIONS, "[Новый]  [Открыть]  [Сохранить]  [Как...]", UI_COMMAND, -1);
        window_row(WINDOW_MESSAGE, message ? message :
                   window_active == WIN_MANUAL ? "УПР+N новый   УПР+O открыть   УПР+S сохранить" :
                   "Вставь текст | Новая строка | Сохрани как ИМЯ", UI_REPLY, -1);
        break;
    }
}

static void draw(void)
{
    update_info();
    char header[WINDOW_INSIDE + 1];
    const char *name = info.name[0] ? info.name : "Новый текст";
    u8 offset = text_length(name);
    memcpy(header, name, offset);
    text_copy(header + offset, view ? "   Просмотр" : info.dirty ? " *" :
              info.device == FD0_VOLUME ? "   FD0" : info.device == FD1_VOLUME ? "   FD1" : "", sizeof(header) - offset);
    window_row(2, header, UI_COMMAND, -1);

    u16 line = start_of_line(caret);
    if (view_top > line)
        view_top = line;
    u16 top = view_top;
    u8 skipped = 0;
    for (; skipped < TEXT_LINES && top < line; ++skipped)
        top = end_of_line(top) + 1;
    if (skipped == TEXT_LINES) {
        top = line;
        for (u8 i = 1; i < TEXT_LINES && top; ++i)
            top = start_of_line(top - 1);
        view_top = top;
    }
    u16 column = caret - line;
    if (column < horizontal)
        horizontal = column;
    else if (column - horizontal >= TEXT_WIDTH)
        horizontal = column - TEXT_WIDTH + 1;
    u16 first = view_top;
    for (u8 row = 0; row < TEXT_LINES; ++row) {
        char text[TEXT_WIDTH + 1] = "";
        u16 last = first <= info.size ? end_of_line(first) : info.size;
        u16 length = first <= last ? last - first : 0;
        u16 n = length > horizontal ? length - horizontal : 0;
        if (n > TEXT_WIDTH)
            n = TEXT_WIDTH;
        if (n && !read(first + horizontal, text, n)) {
            for (u16 i = 0; i < n; ++i)
                if ((u8)text[i] < ' ')
                    text[i] = ' ';
        } else {
            n = 0;
        }
        text[n] = 0;
        starts[row] = first > info.size ? info.size : first;
        ends[row] = last;
        i16 cursor = first == line && !mode ? (i16)(column - horizontal) : -1;
        window_row(TEXT_FIRST + row, text, first == line ? UI_QUESTION : UI_REPLY, cursor);
        first = last + 1;
    }
    draw_actions();
}

static u16 save_as(const char *name, u8 confirmed)
{
    EditorSave request = { .confirmed = confirmed };
    text_copy(request.name, name, sizeof(request.name));
    u16 status = module_call(MOD_EDITOR, BUFFER_SAVE, &request);
    if (status == DN_CONFIRM) {
        text_copy(name_to_replace, name, sizeof(name_to_replace));
        mode = ENTRY_REPLACE;
        return DN_BUSY;
    }
    if (!status) {
        mode = ENTRY_NONE;
        message = info.device == PRIMARY ? "Сохранено на CF v2." :
                  info.device == FD0_VOLUME ? "Сохранено на FD0." : "Сохранено на FD1.";
    }
    return status;
}

static u16 save(void)
{
    update_info();
    if (!info.name[0] || info.untitled) {
        mode = ENTRY_NAME;
        text_copy(entered, info.name, sizeof(entered));
        return DN_BUSY;
    }
    char name[NAME_CAP];
    text_copy(name, info.name, sizeof(name));
    return save_as(name, 0);
}

static u16 enter_name(void)
{
    char name[NAME_CAP];
    const char *end = tool_name(entered, name);
    if (!end || *end)
        return DN_INVALID;
    if (mode == ENTRY_NAME)
        return save_as(name, 0);
    VolumeRequest record = { .parent = info.parent };
    text_copy(record.name, name, sizeof(record.name));
    u16 status = volume_on(info.device, V2_FIND, &record);
    if (status == DN_MISSING && info.parent) {
        record.parent = 0;
        status = volume_on(info.device, V2_FIND, &record);
    }
    if (!status) {
        WindowFile file = { .device = info.device, .id = record.id, .parent = record.parent };
        status = module_call(MOD_EDITOR, BUFFER_REPLACE, &file);
    }
    if (!status) {
        reset_position();
        message = 0;
    }
    return status;
}

static u16 prompt(const WindowEvent *e)
{
    u8 key = e->key;
    if (mode == ENTRY_RESET || mode == ENTRY_REPLACE) {
        if ((e->button & 040) && e->row == WINDOW_ACTIONS)
            key = e->col < (mode == ENTRY_RESET ? 25 : 18) ? '1' : '2';
        if (key == KEY_ESCAPE || key == '2') {
            exit_saved = mode = ENTRY_NONE;
            return DN_BUSY;
        }
        if (key != KEY_ENTER && key != '1')
            return DN_OK;
        if (mode == ENTRY_RESET) {
            module_call(MOD_EDITOR, BUFFER_RESET, (void *)info.parent);
            reset_position();
            return DN_BUSY;
        }
        char name[NAME_CAP];
        text_copy(name, name_to_replace, sizeof(name));
        u16 status = save_as(name, 1);
        return status ? status : exit_saved ? DN_DONE : DN_BUSY;
    }
    if (key == KEY_ESCAPE) {
        exit_saved = mode = ENTRY_NONE;
        return DN_BUSY;
    }
    if (key == KEY_ENTER) {
        u16 status = enter_name();
        return status ? status : exit_saved ? DN_DONE : DN_BUSY;
    }
    u8 length = text_length(entered);
    if (key == KEY_BACKSPACE && length)
        entered[length - 1] = 0;
    else if (key > ' ' && length < sizeof(entered) - 1) {
        entered[length] = key;
        entered[length + 1] = 0;
    } else {
        return DN_OK;
    }
    return DN_BUSY;
}

static u16 edit(u8 key)
{
    u8 insert = key == KEY_ENTER || key >= ' ';
    if (view)
        return DN_READ_ONLY;
    if (!insert && (key == KEY_BACKSPACE ? !caret : caret == info.size))
        return DN_OK;
    u8 byte = key == KEY_ENTER ? '\n' : key;
    EditorSpan span = { .bytes = &byte, .offset = caret - (key == KEY_BACKSPACE),
                        .length = insert, .remove = !insert };
    u16 status = module_call(MOD_EDITOR, BUFFER_EDIT, &span);
    if (!status)
        caret = span.offset + insert;
    return status ? status : DN_BUSY;
}

static u16 event(const WindowEvent *e)
{
    if (mode)
        return prompt(e);
    u8 key = e->key;
    if (e->button & 040) {
        if (e->row >= TEXT_FIRST && e->row < TEXT_FIRST + TEXT_LINES) {
            u8 row = e->row - TEXT_FIRST;
            caret = starts[row] + horizontal + (e->col ? e->col - 1 : 0);
            if (caret > ends[row])
                caret = ends[row];
            return DN_BUSY;
        }
        if (e->row == WINDOW_ACTIONS) {
            if (e->col <= 8)
                key = KEY_APP_NEW;
            else if (e->col <= 19)
                key = KEY_APP_OPEN;
            else if (e->col <= 32)
                key = KEY_APP_SAVE;
            else if (e->col <= 41)
                key = KEY_APP_SAVE_AS;
        }
    }
    switch (key) {
    case KEY_ESCAPE: return DN_DONE;
    case KEY_LEFT: if (caret) --caret; break;
    case KEY_RIGHT: if (caret < info.size) ++caret; break;
    case KEY_HOME: caret = start_of_line(caret); break;
    case KEY_END: caret = end_of_line(caret); break;
    case KEY_UP:
    case KEY_DOWN: {
        u16 line = start_of_line(caret);
        u16 column = caret - line;
        u16 end = end_of_line(caret);
        if (key == KEY_UP && line) {
            end = line - 1;
            line = start_of_line(end);
        } else if (key == KEY_DOWN && end < info.size) {
            line = end + 1;
            end = end_of_line(line);
        }
        caret = column > end - line ? end : line + column;
        break;
    }
    case KEY_APP_SAVE:
    case KEY_APP_SAVE_AS:
    case KEY_APP_OPEN:
    case KEY_APP_NEW:
        if (view)
            return DN_READ_ONLY;
        if (key == KEY_APP_SAVE) {
            u16 status = save();
            return status ? status : DN_BUSY;
        }
        if (key == KEY_APP_OPEN && info.dirty) {
            message = "Сначала сохраните текущий текст.";
            return DN_BUSY;
        }
        entered[0] = 0;
        message = 0;
        if (key == KEY_APP_NEW) {
            if (info.dirty) {
                mode = ENTRY_RESET;
            } else {
                module_call(MOD_EDITOR, BUFFER_RESET, (void *)info.parent);
                reset_position();
            }
        } else {
            mode = key == KEY_APP_OPEN ? ENTRY_OPEN : ENTRY_NAME;
        }
        break;
    case KEY_DELETE:
    case KEY_BACKSPACE:
    case KEY_ENTER: return edit(key);
    default: return key >= ' ' ? edit(key) : DN_OK;
    }
    return DN_BUSY;
}

static u16 named(const char *arg, u8 opening)
{
    if (view)
        return DN_READ_ONLY;
    if (opening && info.dirty) {
        message = "Сначала сохраните текущий текст.";
        return DN_BUSY;
    }
    char name[NAME_CAP];
    const char *end = tool_name(arg, name);
    if (!end || *end)
        return DN_INVALID;
    u16 status;
    if (opening) {
        text_copy(entered, name, sizeof(entered));
        mode = ENTRY_OPEN;
        status = enter_name();
    } else {
        status = save_as(name, 0);
    }
    return status ? status : exit_saved ? DN_DONE : DN_BUSY;
}

static u16 line(const WindowLine *request)
{
    const char *text = request->line;
    const char *arg;
    update_info();
    if (mode == ENTRY_RESET || mode == ENTRY_REPLACE) {
        u8 reply = reply_text(text);
        if (!reply)
            return DN_UNHANDLED;
        request->event->key = reply == REPLY_YES ? '1' : '2';
        return prompt(request->event);
    }
    if ((arg = tool_arg(text, "сохрани как")))
        return named(arg, 0);
    if ((arg = tool_arg(text, "save as")))
        return named(arg, 0);
    if ((arg = tool_arg(text, "открой")))
        return *arg == '/' ? DN_UNHANDLED : named(arg, 1);
    if (mode) {
        if (tool_word(text, "отмена")) {
            request->event->key = KEY_ESCAPE;
            return prompt(request->event);
        }
        char name[NAME_CAP];
        const char *end = tool_name(text, name), *dot = name;
        while (*dot && *dot != '.')
            ++dot;
        if (end && !*end && *dot)
            return named(text, mode == ENTRY_OPEN);
        return DN_UNHANDLED;
    }
    if (tool_word(text, "сохрани") || tool_word(text, "сохрани текст"))
        request->event->key = KEY_APP_SAVE;
    else if (tool_word(text, "новый текст") || tool_word(text, "создай текст"))
        request->event->key = KEY_APP_NEW;
    else if (tool_word(text, "новая строка"))
        request->event->key = KEY_ENTER;
    else if ((arg = tool_arg(text, "вставь")) || (arg = tool_arg(text, "напиши"))) {
        if (view)
            return DN_READ_ONLY;
        if (!*arg)
            return DN_INVALID;
        EditorSpan span = { .bytes = (void *)arg, .offset = caret, .length = text_length(arg) };
        u16 status = module_call(MOD_EDITOR, BUFFER_EDIT, &span);
        if (!status)
            caret += span.length;
        return status ? status : DN_BUSY;
    } else {
        return DN_UNHANDLED;
    }
    return event(request->event);
}

u16 module_main(u16 op, void *arg)
{
    switch (op) {
    case WIN_OPEN: {
        const WindowFile *file = arg;
        WindowFile blank = {.device = WINDOW_DATA};
        if (!file) {
            char path[] = "/USER/DOCS";
            LayoutPath docs = {.path = path};
            if (!module_call(MOD_LAYOUT, LAYOUT_FIND, &docs) && docs.item.kind == V2_DIRECTORY)
                blank.parent = docs.item.id;
            file = &blank;
        }
        view = file && file->view;
        reset_position();
        return module_call(MOD_EDITOR, BUFFER_OPEN, (void *)file);
    }
    case WIN_DRAW: draw(); break;
    case WIN_EVENT: return event(arg);
    case WIN_APP_LINE: return line(arg);
    case WIN_CLOSE: update_info(); return info.dirty ? DN_CONFIRM : DN_OK;
    case WIN_SAVE:
        exit_saved = 1;
        return save();
    case WIN_RELEASE:
        module_call(MOD_EDITOR, BUFFER_RELEASE, 0);
        module_drop(MOD_EDITOR);
        break;
    }
    return DN_OK;
}
