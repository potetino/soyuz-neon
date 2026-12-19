#include "tools_ui.h"
#include "window.h"
#include "meaning.h"

#define PER_PAGE 8
#define MAP_BYTES (V2_MAX_SLOTS / 8)

/* A bit per slot, not a fixed-size list of the first matching names. */
static u8 hits[VOLUME_COUNT][MAP_BYTES];
static u16 serial[VOLUME_COUNT], last[VOLUME_COUNT], failures[VOLUME_COUNT];
static u16 total, page;
static WindowFile visible[PER_PAGE];
static VolumeRequest records[PER_PAGE];
static char pattern[NAME_CAP], input[NAME_CAP];
static u8 editing;

static const char *dot(const char *s)
{
    while (*s && *s != '.') ++s;
    return s;
}

static u8 matches(const char *name)
{
    if (pattern[0] == '*')
        return text_equal(dot(name), pattern + 1);
    if (*dot(pattern))
        return text_equal(name, pattern);
    const char *p = pattern;
    while (*p && *p == *name) { ++p; ++name; }
    return !*p && (!*name || *name == '.');
}

static u16 search(const char *text)
{
    char query[NAME_CAP];
    if (!text || !*text) {
        editing = 1;
        return DN_OK;
    }
    if (text_length(text) >= NAME_CAP)
        return DN_INVALID;
    u8 i = 0;
    while (*text) query[i++] = upper(*text++);
    query[i] = 0;
    u8 extension = query[0] == '*' && query[1] == '.';
    if (extension) query[0] = 'X';
    if (!fs_name(query)) return DN_INVALID;
    if (extension) query[0] = '*';
    text_copy(pattern, query, NAME_CAP);
    editing = page = total = 0;
    memset(hits, 0, sizeof(hits));
    for (u8 device = 0; device < VOLUME_COUNT; ++device) {
        VolumeRequest r = {0};
        last[device] = 0;
        u16 status = volume_on(device, V2_MOUNT, &r);
        serial[device] = r.serial;
        if (!status) {
            while (!(status = volume_on(device, V2_SCAN, &r))) {
                if (r.kind == V2_FILE && matches(r.name)) {
                    u16 index = r.id - 1;
                    hits[device][index >> 3] |= 1 << (index & 7);
                    last[device] = r.id;
                    ++total;
                }
            }
            if (status == DN_MISSING) status = DN_OK;
        }
        failures[device] = status;
    }
    return DN_OK;
}

static void put(char *line, const char *text)
{
    memcpy(line, text, text_length(text));
}

static void number(char *out, u16 value)
{
    if (value >= 10) number(out - 1, value / 10);
    *out = '0' + value % 10;
}

static u16 path(u8 device, u16 id, u8 row)
{
    u8 slot = (row - 4) / 2;
    WindowFile file = {.id = id, .device = device, .view = WINDOW_REVEAL};
    VolumeRequest r = {.id = id};
    char path[110], line[WINDOW_INSIDE + 1];
    u16 end = sizeof(path) - 1;
    path[end] = 0;
    while (r.id) {
        u16 status = volume_on(device, V2_GET, &r);
        if (status || r.serial != serial[device]) return DN_STALE;
        if (r.id == id) {
            if (r.kind != V2_FILE || !matches(r.name)) return DN_STALE;
            file.parent = r.parent;
            records[slot] = r;
        }
        if (r.id != id && r.kind != V2_DIRECTORY) return DN_FORMAT;
        u16 length = text_length(r.name);
        if (length + 4 > end) {
            end -= 3;
            put(path + end, "...");
            break;
        }
        end -= length;
        put(path + end, r.name);
        path[--end] = '/';
        r.id = r.parent;
    }
    memset(line, ' ', WINDOW_INSIDE);
    line[WINDOW_INSIDE] = 0;
    visible[slot] = file;
    line[0] = '1' + slot;
    put(line + 3, device == PRIMARY ? "IDE/CF" : device == FD0_VOLUME ? "Диск 0" : "Диск 1");
    u16 length = sizeof(path) - end - 1;
    if (length <= WINDOW_INSIDE) {
        const char *leaf = path + sizeof(path) - 1;
        while (leaf > path + end && leaf[-1] != '/') --leaf;
        put(line + 13, leaf);
        window_row(row, line, UI_COMMAND, -1);
        window_row(row + 1, path + end, UI_REPLY, -1);
    } else {
        memcpy(line + 10, path + end, length - WINDOW_INSIDE);
        window_row(row, line, UI_COMMAND, -1);
        window_row(row + 1, path + sizeof(path) - 1 - WINDOW_INSIDE, UI_REPLY, -1);
    }
    return DN_OK;
}

static void draw(void)
{
    char line[WINDOW_INSIDE + 1];
    memset(line, ' ', WINDOW_INSIDE);
    line[WINDOW_INSIDE] = 0;
    put(line, "Запрос");
    put(line + 8, pattern);
    put(line + 23, "Найдено");
    number(line + 35, total);
    put(line + 39, "Страница");
    number(line + 51, page + 1);
    line[53] = '/';
    number(line + 58, total ? (total - 1) / PER_PAGE + 1 : 1);
    window_row(2, line, UI_QUESTION, -1);
    memset(visible, 0, sizeof(visible));
    u16 skip = page * PER_PAGE;
    u8 row = 4;
    for (u8 device = 0; device < VOLUME_COUNT && row < 20; ++device) {
        for (u16 i = 0; i < last[device] && row < 20; ++i) {
            if (!hits[device][i >> 3]) { i |= 7; continue; }
            if (!(hits[device][i >> 3] & (1 << (i & 7)))) continue;
            if (skip) { --skip; continue; }
            if (path(device, i + 1, row)) {
                window_row(row, "Запись недоступна. Повторите поиск.", UI_QUESTION, -1);
                window_row(row + 1, "", UI_REPLY, -1);
            }
            row += 2;
        }
    }
    while (row < 20) window_row(row++, "", UI_REPLY, -1);
    if (!total) {
        window_row(6, *pattern ? "Совпадений нет" : "Введите имя или маску и нажмите ВК", UI_REPLY, -1);
        window_row(9, "Имя без расширения       README", UI_COMMAND, -1);
        window_row(11, "Полное имя               README.TXT", UI_COMMAND, -1);
        window_row(13, "Все файлы одного типа    *.TXT", UI_COMMAND, -1);
    }
    if (*pattern) {
        memset(line, ' ', WINDOW_INSIDE);
        for (u8 i = 0; i < VOLUME_COUNT; ++i) {
            u16 error = failures[i];
            put(line + i * 20, !i ? "IDE/CF" : i == 1 ? "Диск 0" : "Диск 1");
            put(line + i * 20 + 8, !error ? "готово" : error == DN_NO_MEDIA || error == DN_TIMEOUT ?
                "недоступен" : "ошибка");
        }
        window_row(21, line, UI_REPLY, -1);
    }
    window_row(22, "[< Назад]     [Дальше >]      [Сначала]      [Выход]", UI_COMMAND, -1);
    if (window_active == WIN_MANUAL) {
        window_row(23, editing ? input : "Стрелки   Листать    Пробел   Искать    1-8   К файлу", UI_QUESTION,
                   editing ? (i16)text_length(input) : -1);
        window_row(24, editing ? "ВК   Искать      ЗБ   Стереть      АР2   Отменить" : "АР2   Вернуться", UI_REPLY, -1);
    } else {
        window_row(23, "Найди README   |   Найди *.TXT   |   Страница 2", UI_REPLY, -1);
        window_row(24, "Прочти 1   Текст    Список   Назад    К файлу 1   Папка", UI_REPLY, -1);
    }
}

static u16 navigate(u8 key)
{
    if (key == KEY_ESCAPE) return DN_DONE;
    if (key == KEY_HOME) page = 0;
    else if (key == KEY_LEFT || key == KEY_UP) {
        if (!page) return DN_OK;
        --page;
    } else if (key == KEY_RIGHT || key == KEY_DOWN) {
        if ((page + 1) * PER_PAGE >= total) return DN_OK;
        ++page;
    } else return DN_OK;
    return DN_BUSY;
}

static u16 reveal(WindowEvent *e, u8 key)
{
    if (key < '1' || key > '8' || !visible[key - '1'].id)
        return DN_INVALID;
    WindowFile file = visible[key - '1'];
    VolumeRequest r = {.id = file.id};
    u16 status = volume_on(file.device, V2_GET, &r);
    if (status || r.serial != serial[file.device] || r.parent != file.parent ||
        r.kind != V2_FILE || !matches(r.name))
        return DN_STALE;
    e->file = file;
    e->next = WINDOW_FOLDER;
    return DN_OK;
}

static u16 command(const WindowLine *request)
{
    const char *line = request->line;
    if (tool_word(line, "список") || tool_word(line, "результаты")) return DN_BUSY;
    const char *row = tool_arg(line, "прочти строку");
    if (row && *row && !row[1] && *row>='0' && *row<='8') {
        if (*row=='0' && total!=1) {
            window_row(WINDOW_MESSAGE,total ? "Какой результат прочитать? Укажите номер 1-8." :
                       "Ничего не найдено. Повторите поиск.",UI_QUESTION,-1);
            return DN_OK;
        }
        u8 index = *row=='0' ? 0 : *row-'1';
        if (!visible[index].id) return DN_INVALID;
        VolumeRequest selected = records[index];
        u16 status = module_call(MOD_CONTEXT,READ_RESULT,&selected);
        if (ram_banks<256) module_drop(MOD_CONTEXT);
        return status;
    }
    const char *item = tool_arg(line, "к файлу");
    if (item) return *item && !item[1] ? reveal(request->event, *item) : DN_INVALID;
    if (tool_word(line, "назад") || tool_word(line, "выше") || tool_word(line, "back"))
        return navigate(KEY_LEFT);
    if (tool_word(line, "дальше") || tool_word(line, "ещё") || tool_word(line, "next"))
        return navigate(KEY_RIGHT);
    if (tool_word(line, "сначала")) return navigate(KEY_HOME);
    const char *p = tool_arg(line, "страница");
    if (!p) return DN_UNHANDLED;
    u16 n = 0;
    while (*p >= '0' && *p <= '9' && n < 2000) n = n * 10 + *p++ - '0';
    if (*p || !n || !total || n > (total - 1) / PER_PAGE + 1) return DN_INVALID;
    page = n - 1;
    return DN_BUSY;
}

static u16 event(WindowEvent *e)
{
    u8 key = e->key;
    if (!key && !(e->button & 040)) return DN_OK;
    if (editing) {
        if (key == KEY_ESCAPE) {
            editing = 0;
            return *pattern ? DN_BUSY : DN_DONE;
        }
        if (key == KEY_ENTER) {
            if (!*input) return DN_INVALID;
            u16 status = search(input);
            return status ? status : DN_BUSY;
        }
        u8 i = text_length(input);
        if (key == KEY_BACKSPACE && i) input[i - 1] = 0;
        else if (key > ' ' && i < NAME_CAP - 1) {
            input[i] = key;
            input[i + 1] = 0;
        } else return DN_OK;
        return DN_BUSY;
    }
    if ((e->button & 040) && e->row >= 4 && e->row < 20)
        key = '1' + (e->row - 4) / 2;
    if (key >= '1' && key <= '8') return reveal(e, key);
    if (e->row == 22 && (e->button & 040))
        key = e->col < 13 ? KEY_LEFT : e->col < 29 ? KEY_RIGHT : e->col < 44 ? KEY_HOME : KEY_ESCAPE;
    if (key == ' ') {
        input[0] = 0;
        editing = 1;
        return DN_BUSY;
    }
    return navigate(key);
}

u16 module_main(u16 op, void *arg)
{
    switch (op) {
    case WIN_OPEN: return search(arg);
    case WIN_EVENT: return event(arg);
    case WIN_APP_LINE: return command(arg);
    case WIN_DRAW: draw(); break;
    }
    return DN_OK;
}
