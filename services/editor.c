#include "core.h"
#include "banks.h"
#include "tools_ui.h"
#include "window.h"
#include "desk.h"

#define HISTORY_LINES 6
typedef char Line[LINE_MAX + 1];

static Line input;
#define history ((Line *)WORK_EDITOR)
#define draft   (history[HISTORY_LINES])
_Static_assert(WORK_EDITOR + (HISTORY_LINES + 1) * sizeof(Line) <= WORK_STORE,
               "Editor history fits in WORK_BANK");
static u8 length, cursor, filled, selected, overflow;

extern void submit_line(const char *line);

u8 editor_busy(void) { return length != 0; }

void editor_redraw(void)
{
    if (window_active != WIN_MANUAL)
        ui_input(input, length, cursor, 1);
}

static void reset_line(void)
{
    input[0] = 0;
    length = cursor = overflow = 0;
    selected = filled;
}

void editor_forget(void)
{
    u16 previous = bank_window(WORK_BANK);
    memset(history, 0, (HISTORY_LINES + 1) * sizeof(Line));
    bank_restore(previous);
    filled = selected = 0;
}

static void remember(void)
{
    u16 previous = bank_window(WORK_BANK);
    if (filled && text_equal(history[filled - 1], input)) {
        bank_restore(previous);
        return;
    }
    if (filled == HISTORY_LINES) {
        for (u8 i = 0; i < HISTORY_LINES - 1; ++i)
            memcpy(history[i], history[i + 1], sizeof(history[i]));
        --filled;
    }
    text_copy(history[filled++], input, sizeof(input));
    bank_restore(previous);
}

void editor_seed(const char *last)
{
    if (*last) {
        u16 previous = bank_window(WORK_BANK);
        text_copy(history[0], last, sizeof(history[0]));
        bank_restore(previous);
        selected = filled = 1;
    }
}

static void recall(u8 key)
{
    if (key == KEY_UP ? !selected : selected == filled)
        return;
    u16 previous = bank_window(WORK_BANK);
    if (key == KEY_UP) {
        if (selected == filled)
            text_copy(draft, input, sizeof(draft));
        --selected;
    } else {
        ++selected;
    }
    overflow = 0;
    text_copy(input, selected == filled ? draft : history[selected], sizeof(input));
    bank_restore(previous);
    length = cursor = text_length(input);
}

static void erase_at(u8 at)
{
    if (at >= length)
        return;
    for (u8 i = at; i < length; ++i)
        input[i] = input[i + 1];
    --length;
}

void editor_insert(u8 key)
{
    if (key < ' ')
        return;
    if (length == LINE_MAX) {
        overflow = 1;
        return;
    }
    for (u8 i = length + 1; i > cursor; --i)
        input[i] = input[i - 1];
    input[cursor++] = key;
    ++length;
}

void editor_step(u8 key)
{
    if (tool_mode && !length && (key == KEY_UP || key == KEY_DOWN ||
        (key == KEY_ENTER && tool_mode == TOOL_BROWSE))) {
        module_call(tool_mode == TOOL_EDIT ? MOD_EDITOR : MOD_TOOLS, TOOL_KEY, (void *)(u16)key);
        editor_redraw();
        return;
    }
    switch (key) {
    case KEY_ENTER:
        if (overflow) {
            ui_line("Строка длиннее 96 символов. Введите заново.");
        } else if (length) {
            ui_journal(0);
            ui_role(UI_COMMAND);
            ui_text("> ");
            ui_line(input);
            ui_role(UI_REPLY);
            remember();
            submit_line(input);
        }
        reset_line();
        break;
    case KEY_ESCAPE:
        reset_line();
        if (group_wait) submit_line("отмена");
        else if (ui_journal_open())
            ui_journal(0);
        else if (tool_mode) {
            module_call(tool_mode == TOOL_EDIT ? MOD_EDITOR : MOD_TOOLS, TOOL_ESCAPE, 0);
            if (!tool_mode)
                module_drop(MOD_APP_PHRASES);
        }
        else if (!window_active)
            dialog_cancel();
        break;
    case KEY_OVERRUN:
        overflow = 1;
        ui_line("Буфер клавиатуры переполнен. Введите заново.");
        break;
    case KEY_BACKSPACE:
        if (cursor)
            erase_at(--cursor);
        break;
    case KEY_DELETE:
        erase_at(cursor);
        break;
    case KEY_LEFT:
        if (cursor)
            --cursor;
        break;
    case KEY_RIGHT:
        if (cursor < length)
            ++cursor;
        break;
    case KEY_HOME:
        cursor = 0;
        break;
    case KEY_END:
        cursor = length;
        break;
    case KEY_UP:
    case KEY_DOWN:
        recall(key);
        break;
    default:
        editor_insert(key);
        break;
    }
    editor_redraw();
}
