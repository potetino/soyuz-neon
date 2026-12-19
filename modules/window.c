#include "display.h"
#include "dialogue.h"
#include "module.h"
#include "mouse.h"
#include "native.h"
#include "programs.h"
#include "runtime.h"
#include "tools_ui.h"
#include "desk.h"
#include "language.h"
#include "system_tools.h"
#include "file_panel.h"
#include "archive.h"
#include "voice.h"

#define LEFT UI_TEXT_LEFT
#define RIGHT (LEFT + 6 * TEXT_COLS)
#define BOTTOM (UI_TEXT_TOP + TEXT_ROWS * UI_ROW_SCANS)
#define EXIT_COLUMN 52

#define app window_app
static u8 parent_app, save_prompt, pace, buttons, pointer, error_visible;
static i16 x, y;
static void show_prompt(void);

static const char *status_text(u16 code)
{
    switch (code) {
    case DN_READ_ONLY: return "Носитель только для чтения.";
    case DN_NO_MEDIA: return "Носитель недоступен.";
    case DN_MISSING: return "Объект не найден.";
    case DN_EXISTS: return "Имя уже занято.";
    case DN_TEXT_LIMIT: return "Текстовый редактор открывает до 4096 байт.";
    case DN_NAME_LIMIT: return "Имя до 8 знаков, расширение до 3. Пример: ПИСЬМО.TXT";
    case DN_TREE_DEPTH: return "Копирование поддерживает до 16 уровней папок.";
    case DN_SLOT_LIMIT: return "Не хватает записей каталога для всей папки.";
    case DN_FULL: return "Недостаточно места или памяти.";
    case DN_STALE: return "Носитель изменился. Откройте заново.";
    case DN_DENIED: return "Действие запрещено.";
    case DN_BUSY: return "Дождитесь завершения текущей операции.";
    case DN_FORMAT:
    case DN_CRC: return "Ошибка формата или контрольной суммы.";
    case DN_INVALID: return "Неверное имя или значение.";
    case DN_TIMEOUT:
    case DN_IO: return "Ошибка ввода-вывода.";
    default: return "Операция недоступна.";
    }
}

static void show_error(u16 code)
{
    error_visible = 1;
    window_row(WINDOW_MESSAGE, status_text(code), UI_QUESTION, -1);
}

static void title(const char *name)
{
    char row[TEXT_COLS];
    memset(row, '-', sizeof(row));
    row[0] = row[TEXT_COLS - 1] = '+';
    if (*name) {
        memcpy(row + 2, name, text_length(name));
        if (text_length(name)<=26) memcpy(row + 28, "[Задачи]", 8);
        memcpy(row + 37, "[? Справка]", 11);
        memcpy(row + EXIT_COLUMN, "[Выход]", 7);
    }
    ui_window_row(*name ? 0 : TEXT_ROWS - 1, row, UI_COMMAND, -1);
}

static void paint(const char *name)
{
    error_visible = 0;
    title(name);
    title("");
    for (u8 row = 1; row < TEXT_ROWS - 1; ++row)
        window_row(row, "", UI_REPLY, -1);
    if (app == MOD_SYSTEM) module_call(MOD_DESK,DESK_LABELS,0);
    module_call(app, WIN_DRAW, 0);
}

static const char *heading(void)
{
    switch (app) {
    case MOD_A2PICO: return " A2PICO / APPLE IIe ";
    case MOD_STUDIO: return " НЕОН СИ  /  Компилятор ";
    case MOD_ARGON: return " АРГОН  /  Музыка и сеть ";
    case MOD_SNAKE: return " ЗМЕЙКА ";
    case MOD_MANAGER: return " МЕНЕДЖЕР ПРИЛОЖЕНИЙ ";
    case MOD_SEARCH: return " ПОИСК ФАЙЛОВ ";
    case MOD_FILES: return " ФАЙЛОВЫЙ МЕНЕДЖЕР ";
    case MOD_SCRIPT_WINDOW: return " ПРИЛОЖЕНИЕ ";
    case MOD_SYSTEM: return " СИСТЕМНЫЕ УТИЛИТЫ ";
    case MOD_CALC: return " КАЛЬКУЛЯТОР ";
    case MOD_BITMAP: return " ПРОСМОТР ИЗОБРАЖЕНИЙ ";
    case MOD_ARCHIVE: return window_utility == UTIL_BACKUP ? " РЕЗЕРВНОЕ КОПИРОВАНИЕ " : " АРХИВАТОР ";
    default: return " ТЕКСТОВЫЙ РЕДАКТОР ";
    }
}

static void focus(u8 mode);

static void restore(Place *item,u8 mode)
{
    app=item->id;
    window_utility=item->utility;
    parent_app=item->parent;
    focus(mode?mode:item->mode);
}

static u8 previous(void)
{
    Switch sw={0};
    if (!parked || module_call(MOD_DESK,DESK_POP,&sw)) return 0;
    restore(&sw.item,0);
    return 1;
}

static void leave(u8 emergency)
{
    ui_pointer(0, 0, 0);
    module_call(app, WIN_RELEASE, 0);
    module_drop(app);
    save_prompt = 0;
    if (parent_app) {
        app = parent_app;
        parent_app = 0;
        if (!emergency) {
            module_call(app, WIN_RESUME, 0);
            paint(heading());
            return;
        }
        module_call(app, WIN_RELEASE, 0);
        module_drop(app);
    }
    if (previous()) return;
    window_active = 0;
    module_drop(MOD_APP_PHRASES);
    ui_window_restore();
}

static void focus(u8 mode)
{
    ui_pointer(0, 0, 0);
    window_active = mode;
    buttons = pointer = 0;
    x = (LEFT + RIGHT) / 2;
    y = (UI_TEXT_TOP + BOTTOM) / 2;
    if (mode == WIN_MANUAL)
        ui_input("Ручное управление", 17, 0, 0);
    else
        editor_redraw();
    paint(heading());
    if (save_prompt)
        show_prompt();
}

static u16 select(u8 target,u8 mode,u8 fresh,u8 file)
{
    if (save_prompt) return DN_BUSY;
    if (target==app) { focus(mode); return DN_OK; }
    Switch sw={.item={app,parent_app,window_utility,window_active==WIN_MANUAL?WIN_MANUAL:WIN_LANGUAGE},
               .target=target,.fresh=fresh,.file=file};
    u16 status=module_call(MOD_DESK,DESK_SWITCH,&sw);
    if (status) return status;
    if (sw.item.id) { restore(&sw.item,mode); return DN_OK; }
    parent_app=0;
    return DN_DONE;
}

static u16 open(const WindowStart *request)
{
    if (graphics_active || native_capture || tool_mode || resource_tests_active())
        return DN_BUSY;
    if (window_active && request->module == MOD_SEARCH && (app == MOD_FILES || app == MOD_SEARCH)) {
        if (app == MOD_FILES && module_call(app, WIN_SUSPEND, 0))
            return DN_BUSY;
        u16 status = module_call(MOD_SEARCH, WIN_OPEN, (void *)request->file);
        if (status) {
            if (app == MOD_FILES) module_drop(MOD_SEARCH);
            return status;
        }
        if (app == MOD_FILES) parent_app = app;
        app = MOD_SEARCH;
        focus(request->mode);
        return DN_OK;
    }
    if (window_active && app!=request->module && ram_banks>=256 &&
        (app!=MOD_SEARCH || (request->module!=MOD_FILES && !parent_app))) {
        u16 s=select(request->module,request->mode,1,!!request->file);
        if (s!=DN_DONE) return s;
        window_active=0;
    }
    if (!window_active && !parked && native_tasks>=4) return DN_BUSY;
    while (window_active) {
        if (request->module == app) {
            if (!request->file && !request->utility) {
                focus(request->mode);
                return DN_OK;
            }
            if (app == MOD_FILES) {
                u16 status = module_call(app, WIN_LOCATION, (void *)request->file);
                if (!status)
                    focus(request->mode);
                return status;
            }
        }
        if (parked) return DN_BUSY;
        if (module_call(app, WIN_CLOSE, 0)) {
            window_row(WINDOW_MESSAGE, "Сначала сохраните изменения в текущем окне.", UI_QUESTION, -1);
            if (window_active == WIN_BACKGROUND)
                ui_line("Сначала сохраните изменения в открытой программе.");
            return DN_OK;
        }
        leave(0);
    }
    if (voice_active)
        module_call(MOD_VOICE, VOICE_RELEASE, 0);
    app = request->module;
    window_utility = request->utility;
    window_active = request->mode;
    void *argument = request->file ? (void *)request->file : (void *)request->utility;
    u16 status = module_call(app, WIN_OPEN, argument);
    if (status) {
        window_active = WIN_INACTIVE;
        module_call(app, WIN_RELEASE, 0);
        module_drop(app);
        if (!previous()) ui_window_restore();
        return status;
    }
    focus(request->mode);
    return DN_OK;
}

static i16 limit(i16 value, i16 high)
{
    if (value < 0)
        return 0;
    return value > high ? high : value;
}

static u8 mouse(WindowEvent *e)
{
    if (++pace & 31)
        return 0;
    MousePacket p;
    if (!mouse_read(&p))
        return 0;
    e->button = p.buttons & ~buttons;
    buttons = p.buttons;
    if (!p.x && !p.y && !e->button)
        return 0;
    x = limit(x - mouse_delta(p.x), RASTER_STRIDE * 8 - 1);
    y = limit(y - mouse_delta(p.y), RASTER_ROWS - 1);
    pointer = x >= LEFT + 3 && x < RIGHT - 3 && y >= UI_TEXT_TOP + 3 && y < BOTTOM - 3;
    if (x >= LEFT && x < RIGHT && y >= UI_TEXT_TOP && y < BOTTOM) {
        e->col = (x - LEFT) / 6;
        e->row = (y - UI_TEXT_TOP) / UI_ROW_SCANS;
    } else {
        e->button = 0;
    }
    return 1;
}

static void show_prompt(void)
{
    window_row(WINDOW_ACTIONS, window_active == WIN_MANUAL ?
               "[1 Сохранить]  [2 Не сохранять]  [3 Отмена]" :
               "Скажите: сохрани, не сохраняй или отмена.", UI_QUESTION, -1);
    window_row(WINDOW_MESSAGE, "Сохранить изменения перед выходом?", UI_QUESTION, -1);
}

static void answer(WindowEvent *e)
{
    u8 key = e->key;
    if ((e->button & 040) && e->row == WINDOW_ACTIONS)
        key = e->col < 16 ? '1' : e->col < 34 ? '2' : '3';
    if (key == '2') {
        leave(0);
    } else if (key == '3' || key == KEY_ESCAPE) {
        save_prompt = 0;
        window_row(WINDOW_MESSAGE, "", UI_REPLY, -1);
        module_call(app, WIN_DRAW, 0);
    } else if (key == '1' || key == KEY_ENTER) {
        u16 status = module_call(app, WIN_SAVE, 0);
        if (!status)
            leave(0);
        else if (status == DN_BUSY) {
            save_prompt = 0;
            module_call(app, WIN_DRAW, 0);
        } else {
            show_error(status);
        }
    }
}

static void finish(WindowEvent *event, u16 status, u8 exit)
{
    if (save_prompt) {
        if (event->key || event->button)
            answer(event);
    } else if (event->next == WINDOW_FOLDER) {
        WindowStart start = {.module = MOD_FILES, .mode = window_active, .file = &event->file};
        status = open(&start);
        if (status) {
            if (window_active) show_error(status);
            else dialog_report(status);
        }
    } else if (event->next == WINDOW_SEARCH) {
        WindowStart start = {.module = MOD_SEARCH, .mode = WIN_MANUAL};
        status = open(&start);
        if (status) show_error(status);
    } else if (event->next == WINDOW_TEXT || event->next == WINDOW_BITMAP) {
        u8 next = event->next == WINDOW_BITMAP ? MOD_BITMAP : MOD_TEXT_WINDOW;
        if (parked && module_call(MOD_DESK,DESK_CONTAINS,(void *)(u16)next)) {
            show_error(DN_BUSY);
            return;
        }
        status = module_call(next, WIN_OPEN, &event->file);
        if (!status) {
            parent_app = app;
            app = next;
            paint(heading());
        } else {
            module_call(next, WIN_RELEASE, 0);
            module_drop(next);
            show_error(status);
        }
    } else if (event->next == WINDOW_EXEC) {
        leave(0);
        status = program_request(PROGRAM_RUN_FILE, (const char *)&event->file);
        if (status)
            dialog_report(status);
    } else if (exit || status == DN_DONE) {
        if (app==MOD_ARGON && transfer_active) {
            window_row(WINDOW_MESSAGE,"Идёт обмен. Для прерывания введите Отмена.",UI_QUESTION,-1);
            return;
        }
        status = module_call(app, WIN_CLOSE, 0);
        if (!status)
            leave(0);
        else if (status == DN_CONFIRM) {
            save_prompt = 1;
            show_prompt();
        } else {
            show_error(status);
        }
    } else if (status == DN_BUSY && window_active != WIN_BACKGROUND) {
        if (error_visible && (event->key || event->button)) {
            error_visible = 0;
            window_row(WINDOW_MESSAGE, "", UI_REPLY, -1);
        }
        module_call(app, WIN_DRAW, 0);
    } else if (status && status != DN_BUSY && window_active != WIN_BACKGROUND) {
        module_call(app, WIN_DRAW, 0);
        show_error(status);
    }
}

static void step(u8 key)
{
    if (key == KEY_WINDOW_ABORT) {
        u8 manual = window_active == WIN_MANUAL;
        leave(1);
        ui_line(manual ? "Ручное управление завершено аварийно." : "Диалог восстановлен.");
        return;
    }
    if (key == KEY_APP_LANGUAGE && window_active == WIN_MANUAL) {
        if (app == MOD_SCRIPT_WINDOW)
            leave(0);
        else
            focus(WIN_LANGUAGE);
        return;
    }
    WindowEvent event = { .key = key };
    u8 moved = window_active == WIN_MANUAL && system_mouse && mouse(&event);
    if (!save_prompt && !event.row && event.col>=28 && event.col<36 && (event.button&040)) {
        module_call(MOD_DESK,DESK_MENU,&event); return;
    }
    if (!event.row && event.col >= 37 && event.col <= 47 && (event.button & 040)) {
        show_help();
        return;
    }
    u8 exit = event.row == 0 && event.col >= EXIT_COLUMN && (event.button & 040);
    u16 status = save_prompt || exit ? DN_OK : module_call(app, WIN_EVENT, &event);
    finish(&event, status, exit);
    if (window_active == WIN_MANUAL && moved)
        ui_pointer(x, y, pointer);
}

static void show_dialog(void)
{
    if (window_active != WIN_BACKGROUND) {
        ui_pointer(0, 0, 0);
        window_active = WIN_BACKGROUND;
        if (app == MOD_BITMAP)
            graphics_restore();
        if (app == MOD_A2PICO)
            module_call(app, WIN_SUSPEND, 0);
        ui_window_restore();
    }
}

static u8 studio_name(const char *s)
{
    return tool_word(s,"компилятор") || tool_word(s,"компилятор си") ||
           tool_word(s,"неон си") || tool_word(s,"ncc") || tool_word(s,"neon c");
}

static u16 line(const char *text)
{
    if (!save_prompt && ram_banks>=256) {
        const char *s=tool_arg(text,"переключись на");
        if (s && studio_name(s)) {
            u16 rc=select(MOD_STUDIO,WIN_LANGUAGE,0,0);
            if (rc==DN_MISSING) ui_line("Компилятор не открыт. Введите «Запусти компилятор».");
            else if (rc) show_error(rc);
            return DN_OK;
        }
        s=tool_arg(text,"открой");
        if (!s) s=tool_arg(text,"запусти");
        if (s) {
            u8 target=tool_word(s,"редактор") || tool_word(s,"блокнот")?MOD_TEXT_WINDOW:
                tool_word(s,"калькулятор")?MOD_CALC:
                tool_word(s,"проводник") || tool_word(s,"файловый менеджер")?MOD_FILES:
                tool_word(s,"аргон")?MOD_ARGON:
                studio_name(s)?MOD_STUDIO:0;
            if (target) {
                WindowStart start={.module=target,.mode=WIN_LANGUAGE};
                u16 result=open(&start);
                if (result) show_error(result);
                return DN_OK;
            }
        }
        if (tool_word(text,"покажи задачи") || tool_word(text,"покажи работающие приложения")) {
            WindowEvent menu={0};
            module_call(MOD_DESK,DESK_MENU,&menu);
            return DN_OK;
        }
    }
    if (parked && !save_prompt && (tool_word(text,"верни предыдущее окно") ||
        tool_word(text,"предыдущее окно"))) return select(0,WIN_LANGUAGE,0,0);
    if (tool_word(text, "покажи диалог")) {
        show_dialog();
        return DN_OK;
    }
    if (app==MOD_ARGON && transfer_active && (tool_arg(text,"переключись") ||
        tool_arg(text,"сверни") || tool_arg(text,"запусти"))) return DN_UNHANDLED;
    WindowEvent event = {0};
    u16 status = DN_UNHANDLED;
    if (save_prompt) {
        if (tool_word(text, "сохрани") || tool_word(text, "да"))
            event.key = '1';
        else if (tool_word(text, "не сохраняй") || tool_word(text, "нет"))
            event.key = '2';
        else if (tool_word(text, "отмена"))
            event.key = '3';
        if (event.key)
            status = DN_OK;
    } else if (tool_word(text, "закрой программу") || tool_word(text, "заверши программу") ||
               tool_word(text, "выход") || tool_word(text, "close program")) {
        status = DN_DONE;
    } else if (tool_word(text, "покажи окно")) {
        status = DN_BUSY;
    } else {
        WindowLine request = { .line = text, .event = &event };
        status = app == MOD_FILES ? program_request(PROGRAM_FILES_LINE, (const char *)&request) :
                                    module_call(app, WIN_APP_LINE, &request);
    }
    if (status == DN_UNHANDLED) {
        if (save_prompt) {
            show_prompt();
            return DN_OK;
        }
        return status;
    }
    if (window_active == WIN_BACKGROUND)
        focus(WIN_LANGUAGE);
    finish(&event, status, 0);
    return DN_OK;
}

u16 module_main(u16 op, void *arg)
{
    if (op==WIN_INSPECT) {
        if (save_prompt || chooser) return DN_BUSY;
        Place *items=arg;
        items[0]=(Place){app,parent_app,window_utility,window_active};
        return parked ? module_call(MOD_DESK,DESK_LIST,items+1) : DN_OK;
    }
    if (op==WIN_CLOSE_GROUP) {
        /* The caller has inspected all contexts before requesting release.
           Skip intermediate focus changes and never repaint a discarded window. */
        Place *items=arg, keep={0};
        u8 count=1+parked;
        if (parked && module_call(MOD_DESK,DESK_CLEAR,0)) return DN_BUSY;
        ui_pointer(0,0,0);
        for (u8 i=0;i<count;i++) {
            Place item=items[i];
            if (item.mode==0) { keep=item; continue; }
            app=item.id; window_utility=item.utility;
            module_call(app,WIN_RELEASE,0);
            module_drop(app);
            if (item.parent) {
                app=item.parent;
                module_call(app,WIN_RELEASE,0);
                module_drop(app);
            }
        }
        parent_app=0;
        if (keep.id) restore(&keep,WIN_LANGUAGE);
        else {
            window_active=app=0;
            module_drop(MOD_APP_PHRASES);
            ui_window_restore();
        }
        return DN_OK;
    }
    if (op == WIN_FILES_FOOTER) {
        module_call(MOD_DESK,DESK_FILES,arg);
        return DN_OK;
    }
    if (op == WIN_TITLE) {
        window_row(23,heading(),UI_QUESTION,-1);
        return DN_OK;
    }
    if (op == WIN_REDRAW) {
        if (window_active == WIN_MANUAL && pointer)
            ui_pointer(x, y, 1);
        paint(heading());
        if (save_prompt)
            show_prompt();
        return DN_OK;
    }
    if (op==WIN_PICK) return select((u16)arg,WIN_LANGUAGE,0,0);
    if (op==WIN_MENU) {
        if (group_wait || save_prompt || app==MOD_BITMAP || app==MOD_A2PICO || app==MOD_SCRIPT_WINDOW)
            return DN_OK;
        WindowEvent e={.key=(u16)arg};
        pace=31;
        u8 moved=chooser && system_mouse && mouse(&e);
        u16 result=module_call(MOD_DESK,DESK_MENU,&e);
        if (moved) ui_pointer(x,y,pointer);
        if (result==DN_BUSY) return DN_OK;
        chooser=0;
        ui_pointer(0,0,0);
        u8 mode=window_active==WIN_MANUAL?WIN_MANUAL:WIN_LANGUAGE;
        if (result==DN_DONE) {
            if (window_active==WIN_BACKGROUND) ui_window_restore();
            else show_dialog();
        } else if (result || select(e.next,mode,0,0)) {
            if (window_active==WIN_BACKGROUND) ui_window_restore();
            else focus(mode);
        }
        return result;
    }
    if (op == WIN_START) {
        const WindowStart *request=arg;
        if (request->module==MOD_SYSTEM && request->utility==UTIL_DISK) {
            if (window_active || parked || native_tasks || transfer_active) return DN_BUSY;
            disk_active=1;
            return DN_OK;
        }
        return open(arg);
    }
    if (op == WIN_LINE && window_active)
        return line(arg);
    if (op == WIN_SHOW_DIALOG && window_active) {
        show_dialog();
        return DN_OK;
    }
    if (op == WIN_STEP && window_active && !chooser) {
        step((u16)arg);
        return DN_OK;
    }
    return DN_INVALID;
}
