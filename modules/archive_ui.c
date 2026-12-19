#include "archive.h"
#include "abi.h"
#include "fs_layout.h"
#include "knowledge.h"
#include "tools_ui.h"
#include "v2_file.h"
#include "window.h"

static char keyboard[LINE_MAX + 1];
static const char *message;
static u8 backend, utility, verifying;

static u8 dar(const char *name)
{
    while (*name && *name != '.')
        ++name;
    return text_equal(name, ".DAR");
}

static u16 find(const char *source, VolumeRequest *item)
{
    char path[LINE_MAX + 1];
    text_copy(path, source, sizeof(path));
    LayoutPath query = {.path = path};
    u16 status = module_call(MOD_LAYOUT, LAYOUT_FIND, &query);
    if (!status)
        *item = query.item;
    return status;
}

static const char *split(char *line)
{
    for (char *p = line; *p; ++p) {
        if (*p != ' ')
            continue;
        const char *tail = tool_arg(p + 1, "в");
        if (!tail)
            tail = tool_arg(p + 1, "to");
        if (tail && *tail) {
            *p = 0;
            return tail;
        }
    }
    return 0;
}

static u16 destination(char *path, ArchiveJob *job, u8 pack)
{
    char *end = path, *slash = 0;
    while (*end) {
        if (*end == '/')
            slash = end;
        ++end;
    }
    const char *leaf = slash ? slash + 1 : path;
    const char *tail = tool_name(leaf, job->name);
    if (!tail || *tail || (pack && !dar(job->name)))
        return DN_INVALID;
    VolumeRequest folder = {.kind = V2_DIRECTORY};
    u16 status = DN_OK;
    if (!slash && utility == UTIL_BACKUP)
        status = find(pack ? "/BACKUP" : "/USER", &folder);
    else if (slash && slash != path) {
        *slash = 0;
        status = find(path, &folder);
    }
    if (status || folder.kind != V2_DIRECTORY)
        return status ? status : DN_INVALID;
    job->parent = folder.id;
    VolumeRequest existing;
    status = v2_named(job->parent, job->name, V2_FIND, &existing);
    return status == DN_MISSING ? DN_OK : status ? status : DN_EXISTS;
}

static u16 profile(const char *name, VolumeRequest *item)
{
    if (tool_word(name, "настройки") || tool_word(name, "settings"))
        return find("/SYSTEM/CONFIG", item);
    if (tool_word(name, "знания") || tool_word(name, "knowledge")) {
        VolumeRequest folder;
        u16 status = find("/AI/KNOW", &folder);
        if (status)
            return status;
        u16 size = know_snapshot();
        status = v2_store(folder.id, "LIVE.DNK", abi_mailbox.buffer.bytes, size, V2_REPLACE);
        return status ? status : find("/AI", item);
    }
    if (tool_word(name, "документы") || tool_word(name, "documents"))
        return find("/USER/DOCS", item);
    return find(name, item);
}

static u16 command(const char *line)
{
    if (backend)
        return DN_BUSY;
    const char *arg = tool_arg(line, utility == UTIL_BACKUP ? "копия" : "упакуй");
    if (!arg)
        arg = tool_arg(line, utility == UTIL_BACKUP ? "backup" : "pack");
    u8 pack = arg != 0, check = 0;
    if (!arg)
        arg = tool_arg(line, utility == UTIL_BACKUP ? "восстанови" : "распакуй");
    if (!arg)
        arg = tool_arg(line, utility == UTIL_BACKUP ? "restore" : "unpack");
    if (!arg) {
        arg = tool_arg(line, "проверь архив");
        if (!arg)
            arg = tool_arg(line, "verify archive");
        check = arg != 0;
    }
    if (!arg)
        return DN_UNHANDLED;
    char paths[LINE_MAX + 1];
    text_copy(paths, arg, sizeof(paths));
    char *dest = check ? 0 : (char *)split(paths);
    if ((!check && !dest) || !paths[0])
        return DN_INVALID;
    ArchiveJob job = {.check_only = check};
    u16 status;
    if (!pack && utility == UTIL_BACKUP) {
        char name[NAME_CAP], full[NAME_CAP + 9] = "/BACKUP/";
        const char *end = tool_name(paths, name);
        if (end && !*end) {
            text_copy(full + 8, name, sizeof(name));
            status = find(full, &job.source);
        } else
            status = find(paths, &job.source);
    } else
        status = pack && utility == UTIL_BACKUP ? profile(paths, &job.source) : find(paths, &job.source);
    if (status)
        return status;
    if (!job.source.id || (!pack && (job.source.kind != V2_FILE || !dar(job.source.name))))
        return DN_INVALID;
    if (!check)
        status = destination(dest, &job, pack);
    if (status)
        return status;
    u8 module = pack ? MOD_PACK : MOD_UNPACK;
    status = module_call(module, ARCHIVE_BEGIN, &job);
    if (!status) {
        backend = module;
        verifying = check;
        message = "Чтение и проверка. Для отмены нажмите АР2.";
        return DN_BUSY;
    }
    module_drop(module);
    return status;
}

static u16 step(u8 key)
{
    u16 status = module_call(backend, key == KEY_ESCAPE ? ARCHIVE_CANCEL : ARCHIVE_STEP, 0);
    if (status == DN_BUSY)
        return DN_OK;
    module_drop(backend);
    backend = 0;
    if (status == DN_DONE || status == DN_CANCELLED) {
        message = status == DN_CANCELLED ? "Операция отменена." :
                  verifying ? "Архив проверен." : "Готово. Запись проверена.";
        return DN_BUSY;
    }
    message = "Операция прервана из-за ошибки.";
    return status;
}

static void draw(void)
{
    if (utility == UTIL_BACKUP) {
        section(2, " Резервное копирование  |   КАТАЛОГ /BACKUP");
        window_row(4, " Документы                  Копия документы в DOCS.DAR", UI_REPLY, -1);
        window_row(5, " Настройки                  Копия настройки в SETUP.DAR", UI_REPLY, -1);
        window_row(6, " Знания                     Копия знания в AI.DAR", UI_REPLY, -1);
        section(9, " ПРОВЕРКА И ВОССТАНОВЛЕНИЕ");
        window_row(11," Проверь архив DOCS.DAR", UI_REPLY, -1);
        window_row(13," Восстанови DOCS.DAR в /USER/RESTORED", UI_REPLY, -1);
        window_row(18," Копия на той же карте не защитит от её поломки.", UI_QUESTION, -1);
    } else {
        section(2, " Архиватор DAR          |   СОЗДАТЬ");
        window_row(4, " Упакуй /USER/DOCS в /BACKUP/DOCS.DAR", UI_REPLY, -1);
        section(7, " ПРОВЕРИТЬ              |   БЕЗ РАСПАКОВКИ");
        window_row(9, " Проверь архив /BACKUP/DOCS.DAR", UI_REPLY, -1);
        section(12," РАСПАКОВАТЬ            |   В НОВУЮ ПАПКУ");
        window_row(14," Распакуй /BACKUP/DOCS.DAR в /TEMP/RESTORED", UI_REPLY, -1);
    }
    section(22, " Отмена                 |   АР2 при ручном управлении");
    window_row(WINDOW_MESSAGE, message ? message : "", UI_QUESTION, -1);
    window_row(WINDOW_ACTIONS, keyboard, UI_COMMAND, *keyboard ? (i16)text_length(keyboard) : -1);
}

u16 module_main(u16 op, void *arg)
{
    switch (op) {
    case WIN_OPEN:
        utility = (u16)arg;
        keyboard[0] = 0;
        message = 0;
        return DN_OK;
    case WIN_DRAW: draw(); return DN_OK;
    case WIN_APP_LINE:
        if (backend) {
            const char *line = ((const WindowLine *)arg)->line;
            return tool_word(line, "отмена") || tool_word(line, "cancel") ? step(KEY_ESCAPE) : DN_BUSY;
        }
        return command(((const WindowLine *)arg)->line);
    case WIN_EVENT: {
        u8 key = ((const WindowEvent *)arg)->key;
        if (backend)
            return step(key);
        if (!key)
            return DN_OK;
        if (key == KEY_ESCAPE)
            return DN_DONE;
        if (key == KEY_ENTER && *keyboard) {
            u16 status = command(keyboard);
            keyboard[0] = 0;
            return status == DN_UNHANDLED ? DN_INVALID : status;
        }
        u16 n = text_length(keyboard);
        if (key == KEY_BACKSPACE && n)
            keyboard[n - 1] = 0;
        else if (key >= ' ' && n < LINE_MAX) {
            keyboard[n] = key;
            keyboard[n + 1] = 0;
        }
        return DN_BUSY;
    }
    case WIN_RELEASE:
        if (backend)
            step(KEY_ESCAPE);
        return DN_OK;
    default: return DN_OK;
    }
}
