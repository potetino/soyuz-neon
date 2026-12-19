#include "module.h"
#include "native.h"
#include "runtime.h"
#include "window.h"
#include "language.h"
#include "tools_ui.h"

#define FIRST_TASK_ROW 6
#define MAX_ROWS (3 + NATIVE_TASK_LIMIT)

typedef struct {
    char name[24];
    u16 memory;
    u8 unit, state, slot;
    BankRef bank;
} Row;

static Row rows[MAX_ROWS], chosen;
static u8 count, selected, confirming;
static u16 refresh;

static const char *state_name(u8 state)
{
    static const char *const names[] = {
        "Защищён", "Готов", "Ожидает", "Завершается", "В фокусе"
    };
    return names[state];
}

static Row *add(const char *name, u8 state, u16 memory, u8 unit)
{
    Row *item = &rows[count++];
    memset(item, 0, sizeof(*item));
    text_copy(item->name, name, sizeof(item->name));
    item->state = state;
    item->memory = memory;
    item->unit = unit;
    return item;
}

static void snapshot(void)
{
    count = 0;
    add("Ядро, экран и службы", TASK_EMPTY, (ARENA_PAGES + VIDEO_PAGES) * 8, 1);
    add("Менеджер приложений", 4, 16, 1);
    if (app_active())
        add(running_app.file.name, app_waiting() ? TASK_ASLEEP : TASK_READY, app_bytes(), 0);
    if (native_tasks) {
        NativeTaskInfo info[NATIVE_TASK_LIMIT];
        if (!module_call(MOD_NATIVE, NATIVE_LIST, info)) {
            for (u8 i = 0; i < NATIVE_TASK_LIMIT; ++i) {
                if (info[i].state) {
                    Row *item = add(info[i].name, info[i].state, 8, 1);
                    item->bank = info[i].bank;
                    item->slot = i;
                }
            }
        }
    }
    if (selected >= count)
        selected = count - 1;
}

static void number(char *where, u16 value)
{
    for (i8 i = 3; i >= 0; --i) {
        where[i] = '0' + value % 10;
        value /= 10;
    }
    for (u8 i = 0; i < 3 && where[i] == '0'; ++i)
        where[i] = ' ';
}

static void draw(void)
{
    char totals[] = "ОЗУ: 0000 КиБ   Свободно в пуле: 0000 КиБ";
    number(totals + 5, ram_banks * 8);
    number(totals + 33, bank_available() * 8);
    window_row(2, totals, UI_COMMAND, -1);
    window_row(4, "Приложение                Состояние          Память", UI_QUESTION, -1);
    for (u8 i = 0; i < MAX_ROWS; ++i) {
        if (i >= count) {
            window_row(FIRST_TASK_ROW + i, "", UI_REPLY, -1);
            continue;
        }
        const Row *item = &rows[i];
        char line[WINDOW_INSIDE + 1];
        memset(line, ' ', WINDOW_INSIDE);
        line[WINDOW_INSIDE] = 0;
        line[0] = i == selected ? '>' : ' ';
        memcpy(line + 2, item->name, text_length(item->name));
        const char *state = state_name(item->state);
        memcpy(line + 26, state, text_length(state));
        number(line + 44, item->memory);
        memcpy(line + 49, item->unit ? "КиБ" : "Б", item->unit ? 3 : 1);
        window_row(FIRST_TASK_ROW + i, line, i == selected ? UI_COMMAND : UI_REPLY, -1);
    }
    if (confirming) {
        char warning[WINDOW_INSIDE + 1] = "Принудительно завершить ";
        text_copy(warning + text_length(warning), chosen.name, NAME_CAP);
        window_row(20, warning, UI_QUESTION, -1);
        window_row(WINDOW_ACTIONS, window_active == WIN_MANUAL ? "[1 Да]   [2 Нет]" :
                   "Ответьте да или нет.", UI_QUESTION, -1);
    } else {
        window_row(20, "", UI_REPLY, -1);
        window_row(WINDOW_ACTIONS, window_active == WIN_MANUAL ?
                   "[1 Завершить]   [2 Принудительно]   АР2: выход" :
                   "Выбери задачу | Заверши задачу ИМЯ | Закрой программу", UI_COMMAND, -1);
    }
}

static u16 stop(const Row *item, u8 force)
{
    if (!item->unit) {
        if (!app_active() || !text_equal(item->name, running_app.file.name))
            return DN_STALE;
        app_cancel();
        ui_operation("ВЫХОД", item->name, DN_CANCELLED);
        return DN_OK;
    }
    NativeStop request = { .bank = item->bank, .slot = item->slot, .force = force };
    return module_call(MOD_NATIVE, NATIVE_STOP, &request);
}

static u16 event(const WindowEvent *e)
{
    u8 key = e->key;
    if ((e->button & 040) && e->row == WINDOW_ACTIONS) {
        if (confirming)
            key = e->col < 9 ? '1' : e->col < 18 ? '2' : key;
        else
            key = e->col < 15 ? '1' : e->col < 34 ? '2' : key;
    }
    if (confirming) {
        if (key == '2' || key == KEY_ESCAPE) {
            confirming = 0;
            return DN_BUSY;
        }
        if (key != '1' && key != KEY_ENTER)
            return DN_OK;
        confirming = 0;
        Row item = chosen;
        u16 status = stop(&item, 1);
        snapshot();
        return status ? status : DN_BUSY;
    }
    if (key == KEY_ESCAPE)
        return DN_DONE;
    if ((e->button & 040) && e->row >= FIRST_TASK_ROW && e->row < FIRST_TASK_ROW + count) {
        selected = e->row - FIRST_TASK_ROW;
    } else if (key == KEY_UP && selected) {
        --selected;
    } else if (key == KEY_DOWN && selected + 1 < count) {
        ++selected;
    } else if (key == '1' || key == '2') {
        if (selected < 2)
            return DN_DENIED;
        chosen = rows[selected];
        if (key == '2') {
            confirming = 1;
        } else {
            Row item = chosen;
            u16 status = stop(&item, 0);
            if (status)
                return status;
        }
    } else if (refresh == clock_quarters) {
        return DN_OK;
    }
    refresh = clock_quarters;
    snapshot();
    return DN_BUSY;
}

static u16 line(const WindowLine *request)
{
    const char *text = request->line;
    WindowEvent *e = request->event;
    if (confirming) {
        u8 reply = reply_text(text);
        if (!reply)
            return DN_UNHANDLED;
        e->key = reply == REPLY_YES ? '1' : '2';
        return event(e);
    }
    if (tool_word(text, "выведи задачи")) {
        snapshot();
        return DN_BUSY;
    }
    const char *name;
    u8 key;
    if ((name = tool_arg(text, "выбери задачу"))) {
        key = 0;
    } else if ((name = tool_arg(text, "заверши задачу"))) {
        key = '1';
    } else if ((name = tool_arg(text, "принудительно заверши задачу"))) {
        key = '2';
    } else {
        return DN_UNHANDLED;
    }
    snapshot();
    u8 matches = 0, chosen_index = selected;
    if (*name) {
        for (u8 i = 0; i < count; ++i) {
            const char *input = name, *candidate = rows[i].name;
            while (*input && lower(*input) == lower(*candidate)) {
                ++input;
                ++candidate;
            }
            if (!*input && !*candidate) {
                ++matches;
                chosen_index = i;
            }
        }
        if (matches != 1)
            return matches ? DN_INVALID : DN_MISSING;
    }
    selected = chosen_index;
    e->key = key;
    return key ? event(e) : DN_BUSY;
}

u16 module_main(u16 op, void *arg)
{
    if (op == WIN_OPEN)
        snapshot();
    else if (op == WIN_DRAW)
        draw();
    else if (op == WIN_EVENT)
        return event(arg);
    else if (op == WIN_APP_LINE)
        return line(arg);
    return DN_OK;
}
