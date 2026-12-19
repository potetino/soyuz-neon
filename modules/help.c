#include "dialogue.h"
#include "system_tools.h"
#include "archive.h"
#include "native.h"
#include "runtime.h"
#include "tools_ui.h"
#include "help_pages.h"
#include "compiler.h"
#include "sdk_io.h"
#include "display.h"

static u8 page;
static const char *topic(void)
{
    if (window_active && window_active != WIN_BACKGROUND) {
        switch (window_app) {
        case MOD_FILES: return files;
        case MOD_SEARCH: return search;
        case MOD_TEXT_WINDOW: return editor;
        case MOD_MANAGER: return manager;
        case MOD_SCRIPT_WINDOW: return script;
        case MOD_SNAKE: return snake;
        case MOD_A2PICO: return apple;
        case MOD_ARGON: return argon;
        case MOD_CALC: return calc;
        case MOD_BITMAP: return bitmap;
        case MOD_SYSTEM:
            if (window_utility == UTIL_SETTINGS) return settings;
            if (window_utility == UTIL_MONITOR) return monitor;
            if (window_utility == UTIL_DISK) return disk;
            return install;
        case MOD_ARCHIVE: return window_utility == UTIL_BACKUP ? backup : archive;
        }
    }
    if (tool_mode)
        return tool_mode == TOOL_EDIT ? notepad : browser;
    if (native_capture)
        return tour;
    if (app_waiting())
        return script;
    return 0;
}

u16 module_main(u16 key, void *arg)
{
    (void)arg;
    if (graphics_active==SDK_DISPLAY) return module_call(MOD_SDK_VIDEO,SDK_HELP,0);
    if (window_active && window_active != WIN_BACKGROUND && window_app==MOD_STUDIO)
        return module_call(MOD_STUDIO, STUDIO_HELP, 0);
    static const char *const pages[] = {home, storage, knowledge};
    const char *body = topic();
    u8 general = !body;
    if (general) {
        if ((key == KEY_RIGHT || key == KEY_DOWN) && page < 2) ++page;
        if ((key == KEY_LEFT || key == KEY_UP) && page) --page;
        body = pages[page];
    }
    char title[WINDOW_INSIDE + 1] = "СПРАВКА   /   ";
    text_copy(title + 14, body, sizeof(title) - 14);
    window_row(0, title, UI_COMMAND, -1);
    body += text_length(body) + 1;
    window_row(1, "", UI_REPLY, -1);
    window_row(2, "ДЕЙСТВИЕ               ПРИМЕР", UI_QUESTION, -1);
    for (u8 row = 3; row < 23; ++row) {
        char line[WINDOW_INSIDE + 1];
        memset(line, ' ', 23);
        line[23] = 0;
        if (*body) {
            u8 length = text_length(body);
            memcpy(line, body, length);
            body += length + 1;
            text_copy(line + 23, body, sizeof(line) - 23);
            body += text_length(body) + 1;
        }
        window_row(row, line, UI_REPLY, -1);
    }
    window_row(23, "", UI_REPLY, -1);
    const char *hint = "Сверни   |   Покажи окно   |   Закрой программу";
    if (general)
        hint = page == 0 ? "1 / 3     >  Файлы и программы" :
               page == 1 ? "2 / 3     <  Начало      >  Знания и управление" :
                           "3 / 3     <  Файлы и программы";
    else if (tool_mode || native_capture || app_waiting() || window_app == MOD_SCRIPT_WINDOW)
        hint = "";
    window_row(24, hint, UI_COMMAND, -1);
    window_row(25, "ВК или АР2   Вернуться                       УПР+Х  Справка", UI_COMMAND, -1);
    return DN_OK;
}
