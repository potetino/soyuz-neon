#include "runtime.h"
#include "window.h"

static u8 shown;

static void draw(void)
{
    char question[256];
    shown = app_question(question, sizeof(question));
    window_row(2, running_app.file.name, UI_COMMAND, -1);
    const char *at = question;
    for (u8 row = 4; row < 13; ++row) {
        char text[WINDOW_INSIDE + 1];
        u8 size = 0;
        while (*at && *at != '\n' && size < WINDOW_INSIDE)
            text[size++] = *at++;
        if (*at == '\n')
            ++at;
        text[size] = 0;
        window_row(row, text, UI_QUESTION, -1);
    }
    window_row(22, shown ? "Выберите число." : "Ожидание вопроса.", UI_REPLY, -1);
    window_row(WINDOW_ACTIONS, "[0] [1] [2] [3] [4] [5] [6] [7] [8] [9]", UI_COMMAND, -1);
}

static u16 event(const WindowEvent *e)
{
    if (e->key == KEY_ESCAPE || !app_active())
        return DN_DONE;
    if (!app_waiting())
        return DN_OK;
    u8 key = e->key;
    if ((e->button & 040) && e->row == WINDOW_ACTIONS && e->col > 0 && e->col < 41)
        key = '0' + (e->col - 1) / 4;
    if (key >= '0' && key <= '9') {
        shown = 0;
        return app_answer(key - '0');
    }
    return shown ? DN_OK : DN_BUSY;
}

u16 module_main(u16 op, void *arg)
{
    if (op == WIN_OPEN)
        return app_active() ? DN_OK : DN_MISSING;
    if (op == WIN_DRAW)
        draw();
    else if (op == WIN_EVENT)
        return event(arg);
    return DN_OK;
}
