#include "alias.h"
#include "app_intents.h"
#include "native.h"
#include "correction.h"

u16 module_main(u16 op, void *arg)
{
    (void)op;
    Rewrite *request = arg;
    const char *s = request->input;
    if (group_candidate(s)) return DN_GROUP;
    char *out = request->output;
    if (tool_mode == TOOL_BROWSE)
        return REWRITE(browser, s, out) ? DN_OK : DN_UNHANDLED;
    if (tool_mode == TOOL_EDIT)
        return REWRITE(notepad, s, out) ? DN_OK : DN_UNHANDLED;
    if (REWRITE(common, s, out))
        return DN_OK;
    if (!window_active && native_capture)
        return REWRITE(tour, s, out) ? DN_OK : DN_UNHANDLED;
    u8 matched = 0;
    switch (window_app) {
    case MOD_FILES: matched = REWRITE(files, s, out); break;
    case MOD_TEXT_WINDOW: matched = REWRITE(editor, s, out); break;
    case MOD_MANAGER: matched = REWRITE(manager, s, out); break;
    case MOD_SNAKE: matched = REWRITE(snake, s, out); break;
    case MOD_ARGON: matched = REWRITE(argon, s, out); break;
    case MOD_A2PICO: matched = REWRITE(apple, s, out); break;
    case MOD_CALC: matched = REWRITE(calc, s, out); break;
    case MOD_SYSTEM: matched = REWRITE(system, s, out); break;
    case MOD_BITMAP: matched = REWRITE(bitmap, s, out); break;
    case MOD_ARCHIVE: matched = REWRITE(archive, s, out); break;
    }
    if (matched) return DN_OK;
    /* Leave canonical navigation, literal payloads and manual input to the app. */
    if (window_active != WIN_LANGUAGE || tool_word(s, "дальше") ||
        tool_word(s, "назад") || tool_word(s, "выше") || tool_word(s, "список") ||
        tool_word(s, "дискеты") || tool_word(s, "да") || tool_word(s, "нет") ||
        tool_word(s, "стоп") || tool_word(s, "играй") || tool_word(s, "отмена"))
        return DN_UNHANDLED;
    if (window_app != MOD_FILES && window_app != MOD_CALC)
        for (const char *c = s; *c; ++c)
            if (*c == ' ') return DN_UNHANDLED;
    return module_call(MOD_UNDERSTAND, CORRECT_WINDOW, request);
}
