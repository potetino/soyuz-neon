#include "display.h"
#include "coach.h"
#include "wordbank.h"
#include "correction.h"
#include "app_registry.h"
#include "fs_layout.h"
#include "native.h"
#include "programs.h"
#include "runtime.h"
#include "system_tools.h"
#include "tools_ui.h"
#include "window.h"

typedef struct {
    const char *title, *alias, *english;
    u8 module;
} Builtin;

static const Builtin builtins[] = {
    {"A2PICO", "эппл", "apple", MOD_A2PICO},
    {"АРГОН", "аргон", "argon", MOD_ARGON},
    {"Файловый менеджер", "файлы", "files", MOD_FILES},
    {"Текстовый редактор", "блокнот", "editor", MOD_TEXT_WINDOW},
    {"Менеджер приложений", "диспетчер", "tasks", MOD_MANAGER},
    {"Змейка", "змейку", "snake", MOD_SNAKE},
};

static u8 same(const char *a, const char *b)
{
    while (*a && lower(*a) == lower(*b)) {
        ++a;
        ++b;
    }
    return lower(*a) == lower(*b);
}

static u8 known_window(const char *name)
{
    for (u8 i = 0; i < sizeof(builtins) / sizeof(builtins[0]); ++i) {
        const Builtin *app = &builtins[i];
        if (same(name, app->title) || same(name, app->alias) || same(name, app->english))
            return app->module;
    }
    return tool_word(name, "редактор") ? MOD_TEXT_WINDOW : MOD_COUNT;
}

static u8 program_type(const FileRef *file)
{
    return file->file.type == FT_APP || file->file.type == FT_GAME;
}

static void catalog(void)
{
    ui_line("Программы на компьютере");
    ui_line("Встроенные:");
    for (u8 i = 0; i < sizeof(builtins) / sizeof(builtins[0]); ++i)
        ui_line(builtins[i].title);
    for (u8 volume = 0; volume < VOLUME_COUNT; ++volume) {
        u16 status = fs_mount(volume);
        u8 found = 0;
        ui_text(volume_name(volume));
        ui_line(status == DN_NO_MEDIA ? " — нет носителя" : status ? " — каталог недоступен" : ":");
        if (status)
            continue;
        u16 after = 0;
        for (u8 i = 0; i < CATALOG_COUNT; ++i) {
            FileRef ref;
            if (fs_next_reference(volume, &after, &ref))
                break;
            if (program_type(&ref)) {
                ui_line(ref.file.name);
                found = 1;
            }
        }
        if (volume == PRIMARY) {
            VolumeRequest game = {.name = "GAMES"};
            if (!volume_call(V2_FIND, &game) && game.kind == V2_DIRECTORY) {
                game.parent = game.id;
                game.id = 0;
                while (!volume_call(V2_NEXT, &game)) {
                    if (game.kind == V2_FILE) {
                        ui_line(game.name);
                        found = 1;
                    }
                }
            }
        }
        if (!found)
            ui_line("Программ нет.");
    }
    module_call(MOD_REGISTRY, REG_LIST, 0);
}

/* The grammar has already recognized the two words before a launch target. */
static const char *skip_word(const char *line)
{
    while (*line == ' ')
        ++line;
    while (*line && *line != ' ')
        ++line;
    while (*line == ' ')
        ++line;
    return line;
}

static void trim(char *name)
{
    u16 length = text_length(name);
    while (length && (name[length - 1] == ' ' || name[length - 1] == '.' ||
                      name[length - 1] == '?' || name[length - 1] == '!' ||
                      name[length - 1] == '"'))
        name[--length] = 0;
}

enum { ANY_VOLUME = 255, INVALID_VOLUME = 254 };

static u8 volume_suffix(const char *suffix)
{
    const char *location = tool_arg(suffix, "с");
    if (!location) location = tool_arg(suffix, "c");
    if (!location) location = tool_arg(suffix, "на");
    if (!location) location = suffix;
    if (tool_word(location, "ide") || tool_word(location, "cf") ||
        tool_word(location, "ide/cf") || tool_word(location, "cf/ide") ||
        tool_word(location, "системного диска") || tool_word(location, "системном диске") ||
        tool_word(location, "системный диск"))
        return PRIMARY;
    if (tool_word(location, "fd0")) return FD0_VOLUME;
    if (tool_word(location, "fd1")) return FD1_VOLUME;
    static const char *const words[] = {"диска", "диске", "дисковода", "дискеты",
                                        "дискете", "диск", "дискета"};
    for (u8 i = 0; i < sizeof(words) / sizeof(words[0]); ++i) {
        const char *number = tool_arg(location, words[i]);
        if (!number || !*number) continue;
        if (tool_word(number, "0") || tool_word(number, "ноль")) return FD0_VOLUME;
        if (tool_word(number, "1") || tool_word(number, "один")) return FD1_VOLUME;
        return INVALID_VOLUME;
    }
    return ANY_VOLUME;
}

static u8 qualifier(char *name)
{
    for (char *part = name; *part; ++part) {
        if (*part != ' ')
            continue;
        u8 volume = volume_suffix(part + 1);
        if (volume == ANY_VOLUME)
            continue;
        *part = 0;
        trim(name);
        return volume;
    }
    return ANY_VOLUME;
}

static u16 find_on_disk(u8 volume, const char *name, FileRef *ref, u8 *matches)
{
    u16 status = fs_mount(volume);
    if (status)
        return status;
    char filename[NAME_CAP];
    const char *tail = tool_name(name, filename);
    FileRef candidate;
    if (tail && !*tail && !fs_lookup(volume, filename, &candidate) && program_type(&candidate)) {
        *ref = candidate;
        ++*matches;
        return DN_OK;
    }
    u16 after = 0;
    for (u8 slot = 0; slot < CATALOG_COUNT; ++slot) {
        if (fs_next_reference(volume, &after, &candidate))
            break;
        if (!program_type(&candidate))
            continue;
        text_copy(filename, candidate.file.name, sizeof(filename));
        if (!same(name, filename)) {
            char *dot = filename;
            while (*dot && *dot != '.')
                ++dot;
            *dot = 0;
        }
        if (same(name, filename)) {
            *ref = candidate;
            ++*matches;
        }
    }
    return DN_OK;
}

static u16 run_file(const FileRef *file)
{
    u8 before = native_tasks;
    u16 status = dialog_exec(file);
    if (!status && native_tasks > before) {
        NativeControl request = { .file = *file, .mode = NATIVE_LANGUAGE };
        status = module_call(MOD_NATIVE, NATIVE_CONTROL, &request);
    }
    return status;
}

static void package_ref(const VolumeRequest *item, NativePackage *file)
{
    file->device = item->device;
    file->lba = item->offset;
    file->sectors = item->count;
    text_copy(file->name, item->name, sizeof(file->name));
}

static u16 start_package(NativePackage *file)
{
    /* The streaming player reads its extent directly and can use this idle bank. */
    static const u8 idle[] = {
        MOD_VOLUME, MOD_PHRASES, MOD_APP_PHRASES, MOD_UNDERSTAND,
        MOD_SPELLING, MOD_RESOLVE, MOD_CONTEXT, MOD_BOOK, MOD_DISK_MEDIA
    };
    for (u8 i=0; i<sizeof(idle); ++i) module_drop(idle[i]);
    if (dictionary.layers[0].cache.serial || dictionary.layers[1].cache.serial)
        module_call(MOD_LEX_START,DICT_RELEASE,&dictionary);
    module_drop(MOD_LEX_START);
    /* Route a cached, idle scheduler into a low slot alongside the loader. */
    if (!native_tasks && ram_banks <= 2048 / 8) {
        /* Streaming needs 204 contiguous arena pages on a 2 MiB machine.
           A previous memory report or catalog can leave a high bank pinned. */
        if (!resource_tests_active())
            module_drop(MOD_DIAGNOSTICS);
        module_drop(MOD_REGISTRY);
        module_drop(MOD_LAYOUT);
        /* The assistant has returned and the dialog has no pending edit.
           Keep a single extent for the loader. DAY reloads its saved agenda. */
        if (!coaching) {
            static const u8 cached[] = {
                MOD_ASSIST, MOD_WHEN, MOD_DOMESTIC, MOD_MEANING, MOD_DAY,
                MOD_MORPH, MOD_LANGUAGE, MOD_DIALOG_IO
            };
            for (u8 i=0; i<sizeof(cached); ++i) module_drop(cached[i]);
        }
        module_drop(MOD_NATIVE);
    }
    return module_call(MOD_NATIVE, NATIVE_START_PACKAGE, file);
}

static u16 find_package(u8 device, const char *name, NativePackage *file)
{
    LayoutPath request = {.path = name, .device = device};
    u16 status = module_call(MOD_LAYOUT, LAYOUT_PACKAGE, &request);
    module_drop(MOD_LAYOUT);
    if (!status) {
        package_ref(&request.item, file);
    } else if (!window_active && status == DN_MISSING) {
        module_drop(MOD_VOLUME);
    }
    return status;
}

static u16 run_item(const WindowFile *item)
{
    FileRef file;
    u16 status = fs_ref_id(item->device, item->id, &file);
    if (!status)
        return run_file(&file);
    if (status != DN_MISSING)
        return status;
    VolumeRequest extent = {.id = item->id};
    status = volume_on(item->device, V2_EXTENT, &extent);
    if (status)
        return status;
    NativePackage package;
    package_ref(&extent, &package);
    return start_package(&package);
}

static u16 transfer_file(const FileRef *file)
{
    u16 magic[2];
    u16 read_status = file->file.length < sizeof(magic) ? DN_FORMAT : fs_read(file, 0, magic, sizeof(magic));
    if (read_status)
        return read_status;
    if (magic[0] == 0x4e44 && magic[1] == 0x5041) {
        if (app_active()) {
            if (running_app.serial != file->serial || running_app.volume != file->volume ||
                memcmp(&running_app.file, &file->file, sizeof(file->file)))
                return DN_BUSY;
        } else {
            u16 status = dialog_exec(file);
            if (status)
                return status;
        }
        WindowStart script = { .module = MOD_SCRIPT_WINDOW, .mode = WIN_MANUAL };
        return window_request(WIN_START, &script);
    }
    NativeControl request = { .file = *file, .mode = NATIVE_MANUAL };
    u16 status = native_tasks ? module_call(MOD_NATIVE, NATIVE_CONTROL, &request) : DN_MISSING;
    if (status == DN_MISSING && file->file.type == FT_APP) {
        NativeHeader header;
        if (file->file.length >= sizeof(header) && !fs_read(file, 0, &header, sizeof(header)) &&
            header.magic[0] == 0x4e44 && header.magic[1] == 0x5845 && (header.rights & NATIVE_GALLERY))
            return dialog_exec(file);
    }
    if (status == DN_MISSING || status == DN_UNSUPPORTED) {
        ui_line("У программы нет режима ручного ввода.");
        return DN_OK;
    }
    return status;
}

static u16 registered(RegistryLaunch *entry, u8 manual)
{
    if (entry->target == REG_WINDOW) {
        WindowStart start = {.module = entry->window, .mode = manual ? WIN_MANUAL : WIN_LANGUAGE,
                             .utility = entry->utility};
        return window_request(WIN_START, &start);
    }
    /* A DNX installed in APPS can use a background service (e.g. TCP).
       Do not close it on behalf of the newly started client. */
    if (!manual && window_active==WIN_BACKGROUND && entry->target==REG_LEGACY &&
        entry->file.file.parent)
        return run_file(&entry->file);
    if (window_active) {
        char close[] = "закрой программу";
        window_request(WIN_LINE, close);
        if (window_active)
            return DN_BUSY;
    }
    if (entry->target == REG_LEGACY)
        return manual ? transfer_file(&entry->file) : run_file(&entry->file);
    u16 status = DN_OK;
    if (!manual || !app_active() || running_app.file.type || running_app.file.id != entry->local)
        status = module_call(MOD_REGISTRY, REG_SCRIPT, &entry->local);
    if (!status && manual) {
        WindowStart start = {.module = MOD_SCRIPT_WINDOW, .mode = WIN_MANUAL};
        status = window_request(WIN_START, &start);
    }
    return status;
}

static u16 open_program(u8 manual, const char *line)
{
    const char *arg = manual ? tool_arg(line, "передай управление программой") :
                              skip_word(skip_word(line));
    if (manual && !arg)
        arg = tool_arg(line, "отдай управление программой");
    if (manual && !arg)
        arg = tool_arg(line, "control program");
    u8 literal = arg && *arg == '"';
    if (literal)
        ++arg;
    char name[LINE_MAX + 1];
    text_copy(name, arg ? arg : "", sizeof(name));
    trim(name);
    u8 volume = qualifier(name);
    if (volume == INVALID_VOLUME) {
        ui_line("Укажите IDE/CF, Диск 0 или Диск 1.");
        return DN_OK;
    }
    if (!name[0] || tool_word(name, "менеджер") || tool_word(name, "программа")) {
        if (window_active)
            window_request(WIN_SHOW_DIALOG, 0);
        ui_role(UI_QUESTION);
        ui_line(manual ? "Какой программе передать управление?" : "Какую программу запустить?");
        ui_line("Введите «Выведи программы» для списка.");
        ui_role(UI_REPLY);
        return DN_OK;
    }
    u8 corrected = literal;
retry:
    if (volume == ANY_VOLUME && tool_word(name, "плеер")) {
        if (window_active)
            window_request(WIN_SHOW_DIALOG, 0);
        ui_role(UI_QUESTION);
        ui_line("Какой источник звука использовать?");
        ui_role(UI_REPLY);
        ui_line("«Встроенный звук» - проверка динамика.");
        ui_line("«Запусти Аргон» - музыка с платы АРГОН.");
        return DN_OK;
    }
    if (volume == ANY_VOLUME && !manual && tool_word(name, "встроенный звук")) {
        if (graphics_active || native_capture)
            return DN_BUSY;
        if (!system_sound) {
            ui_line("Звук выключен в настройках ОС.");
            return DN_OK;
        }
        u16 status = module_call(MOD_GALLERY, GALLERY_TEST, 0);
        module_drop(MOD_GALLERY);
        if (!status)
            ui_line("Встроенный звук. Проверочная мелодия завершена.");
        return status;
    }
    u8 builtin = known_window(name);
    if (builtin != MOD_COUNT && volume == ANY_VOLUME) {
        WindowStart request = { .module = builtin, .mode = manual ? WIN_MANUAL : WIN_LANGUAGE };
        return window_request(WIN_START, &request);
    }
    /* Built-in utilities have signed-off SYS targets in APP.INF. Avoid
       probing removable media for a utility explicitly named by the user. */
    if (volume == ANY_VOLUME) {
        RegistryLaunch entry = {.name = name};
        u16 status = module_call(MOD_REGISTRY, REG_UTILITY, &entry);
        if (!status)
            return registered(&entry, manual);
        if (status != DN_UNHANDLED && status != DN_MISSING)
            return status;
    }
    const char *file = name;
    if (tool_word(name, "презентация") || tool_word(name, "презентацию"))
        file = "TOUR.DNX";
    if (volume==ANY_VOLUME && tool_word(file,"tour.dnx")) volume=PRIMARY;
    FileRef ref;
    NativePackage package = {0};
    u8 matches = 0;
    for (u8 device = 0; device < VOLUME_COUNT; ++device) {
        if (volume != ANY_VOLUME && volume != device)
            continue;
        u16 status = find_on_disk(device, file, &ref, &matches);
        if (status && volume == device)
            return status;
    }
    if (!matches && !manual && volume != ANY_VOLUME) {
        u16 status = find_package(volume, file, &package);
        if (status && status != DN_MISSING)
            return status;
    }
    if (!matches && volume == ANY_VOLUME) {
        RegistryLaunch entry = {.name = name};
        u16 status = module_call(MOD_REGISTRY, REG_FIND, &entry);
        if (!status)
            return registered(&entry, manual);
        if (tool_word(name, "диск") || tool_word(name, "disk") || tool_word(name, "дисковая утилита")) {
            WindowStart request = {.module = MOD_SYSTEM, .mode = manual ? WIN_MANUAL : WIN_LANGUAGE,
                                   .utility = UTIL_DISK};
            return window_request(WIN_START, &request);
        }
        if (status != DN_MISSING && status != DN_NO_MEDIA)
            return status;
    }
    if (!matches && !package.lba && !manual && volume == ANY_VOLUME) {
        const char *ext = file;
        while (*ext && *ext != '.')
            ++ext;
        if (tool_word(ext, ".dnx"))
            find_package(PRIMARY, file, &package);
    }
    if (!matches && !package.lba && volume == ANY_VOLUME && !manual && !corrected && !safe_mode) {
        u16 status = module_call(MOD_UNDERSTAND, CORRECT_APP, name);
        if (status == DN_DONE)
            return DN_OK;
        if (!status) {
            corrected = 1;
            goto retry;
        }
    }
    if (!matches && !package.lba) {
        if (window_active)
            window_request(WIN_SHOW_DIALOG, 0);
        ui_line(manual ? "Оконное приложение с таким именем не найдено." : "Программа не найдена.");
        return DN_OK;
    }
    if (matches > 1) {
        if (window_active)
            window_request(WIN_SHOW_DIALOG, 0);
        ui_role(UI_QUESTION);
        ui_line("Найдено несколько программ. Укажите расширение или носитель.");
        ui_role(UI_REPLY);
        return DN_OK;
    }
    if (window_active) {
        char close[] = "закрой программу";
        window_request(WIN_LINE, close);
        if (window_active)
            return DN_OK;
    }
    if (package.lba)
        return start_package(&package);
    return manual ? transfer_file(&ref) : run_file(&ref);
}

static u16 native_line(const char *line)
{
    u8 key;
    if (tool_word(line, "следующий слайд") || tool_word(line, "дальше") ||
        tool_word(line, "следующий"))
        key = KEY_RIGHT;
    else if (tool_word(line, "предыдущий слайд") || tool_word(line, "назад"))
        key = KEY_LEFT;
    else if (tool_word(line, "закрой программу") || tool_word(line, "заверши программу") ||
             tool_word(line, "закрой презентацию") || tool_word(line, "выход"))
        key = '6';
    else if (tool_word(line, "первый слайд"))
        key = '1';
    else if (tool_word(line, "последний слайд"))
        key = '8';
    else if (tool_word(line, "автопоказ"))
        key = ' ';
    else if (tool_word(line, "покажи ресурсы презентации"))
        key = '9';
    else if (tool_word(line, "покажи диалог")) {
        graphics_restore();
        return DN_OK;
    }
    else {
        graphics_restore();
        return DN_UNHANDLED;
    }
    if (native_key)
        return DN_BUSY;
    native_key = key;
    return DN_OK;
}

static u16 files_line(const WindowLine *request)
{
    static const struct {
        const char *verb;
        u8 key, named;
    } commands[] = {
        {"открой", KEY_ENTER, 1}, {"просмотри", '3', 1}, {"редактируй", '4', 1},
        {"запусти файл", '0', 1}, {"скопируй", '5', 1}, {"перемести", '6', 1},
        {"переименуй", '7', 1}, {"удали", '8', 1}, {"создай папку", '9', 2},
        {"выбери файл", KEY_HOME, 1}, {"назад", KEY_BACKSPACE, 0},
        {"левая панель", KEY_LEFT, 0}, {"правая панель", KEY_RIGHT, 0},
        {"сменить левый диск", '1', 0}, {"сменить правый диск", '2', 0},
        {"дальше", KEY_DOWN, 0}, {"выше", KEY_UP, 0},
    };
    WindowFileAction action = { .event = request->event };
    const char *location = tool_arg(request->line, "открой");
    u8 volume = volume_suffix(location ? location : request->line);
    if (volume < VOLUME_COUNT) {
        action.select_volume = volume + 1;
        return module_call(MOD_FILES, WIN_FILE_ACTION, &action);
    }
    if (volume == INVALID_VOLUME) return DN_INVALID;
    if (tool_word(request->line, "да") || tool_word(request->line, "нет") ||
        tool_word(request->line, "отмена")) {
        action.reply = 1;
        action.key = tool_word(request->line, "да") ? '1' : KEY_ESCAPE;
        return module_call(MOD_FILES, WIN_FILE_ACTION, &action);
    }
    char name[NAME_CAP], second[NAME_CAP];
    for (u8 i = 0; i < sizeof(commands) / sizeof(commands[0]); ++i) {
        const char *arg = tool_arg(request->line, commands[i].verb);
        if (!arg || (!commands[i].named && *arg))
            continue;
        action.key = commands[i].key;
        const char *object = tool_arg(arg, "папку");
        if (!object)
            object = tool_arg(arg, "каталог");
        if (!object)
            object = tool_arg(arg, "файл");
        if (object && *object)
            arg = object;
        if (action.key == KEY_ENTER || action.key == '3' || action.key == '4') {
            const char *part = arg;
            while (*part && *part != '/')
                ++part;
            if (*part || tool_word(arg, "мои документы") || tool_word(arg, "мои файлы") ||
                tool_word(arg, "доки"))
                return DN_UNHANDLED;
        }
        if (*arg) {
            arg = tool_name(arg, name);
            if (!arg)
                return DN_NAME_LIMIT;
            if (action.key == '9')
                action.argument = name;
            else
                action.target = name;
            if (action.key == '7') {
                arg = tool_arg(arg, "в");
                if (!arg)
                    return DN_INVALID;
                arg = tool_name(arg, second);
                action.argument = second;
            }
            if (!arg || *arg)
                return DN_NAME_LIMIT;
        } else if (action.key == '7' || action.key == '9' || action.key == KEY_HOME) {
            return DN_INVALID;
        }
        return module_call(MOD_FILES, WIN_FILE_ACTION, &action);
    }
    return DN_UNHANDLED;
}

u16 module_main(u16 op, void *arg)
{
    switch (op) {
    case PROGRAM_LIST: catalog(); return DN_OK;
    case PROGRAM_RUN: return open_program(0, arg);
    case PROGRAM_TRANSFER: return open_program(1, arg);
    case PROGRAM_NATIVE_LINE: return native_line(arg);
    case PROGRAM_FILES_LINE: return files_line(arg);
    case PROGRAM_RUN_FILE: return run_item(arg);
    case PROGRAM_SYSTEM_LINE: {
        const char *line = arg;
        if (tool_word(line, "show programs") || tool_word(line, "list programs")) {
            catalog();
            return DN_OK;
        }
        if (tool_arg(line, "run program"))
            return open_program(0, line);
        if (tool_arg(line, "control program"))
            return open_program(1, line);
        const char *name = tool_arg(line, "найди программу");
        if (!name)
            name = tool_arg(line, "find program");
        if (name && *name)
            return module_call(MOD_REGISTRY, REG_DESCRIBE, (void *)name);
        if (tool_arg(line, "установи") || tool_arg(line, "зарегистрируй") ||
            tool_arg(line, "сними") || tool_arg(line, "подтверди") ||
            tool_arg(line, "удали программу") || tool_arg(line, "install") ||
            tool_arg(line, "register") || tool_arg(line, "unregister") ||
            tool_arg(line, "confirm") || tool_arg(line, "uninstall"))
            return module_call(MOD_REGISTRY, REG_COMMAND, arg);
        if (tool_arg(line, "покажи") || tool_arg(line, "открой") || tool_arg(line, "найди") ||
            tool_arg(line, "создай") || tool_arg(line, "редактируй") ||
            tool_arg(line, "show") || tool_arg(line, "open") || tool_arg(line, "find") ||
            tool_arg(line, "create") || tool_arg(line, "mkdir") || tool_arg(line, "edit"))
            return module_call(MOD_LAYOUT, LAYOUT_LINE, arg);
        return DN_UNHANDLED;
    }
    default: return DN_INVALID;
    }
}
