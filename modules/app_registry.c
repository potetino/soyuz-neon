#include "abi.h"
#include "compiler.h"
#include "archive.h"
#include "app_registry.h"
#include "module.h"
#include "system_tools.h"
#include "tools_ui.h"
#include "v2_file.h"

enum Field { SIGNATURE, ID, TITLE_RU, TITLE_EN, EXECUTABLE, ROLE, ALIASES, FORMATS,
             VERSION, NEEDS, FIELDS };

typedef struct {
    const char *name;
    u8 module;
    u16 utility;
} Trusted;

static const Trusted trusted[] = {
    {"SYS:NCC", MOD_STUDIO, 0},
    {"SYS:A2PICO", MOD_A2PICO, 0}, {"SYS:ARGON", MOD_ARGON, 0},
    {"SYS:FILES", MOD_FILES, 0}, {"SYS:EDITOR", MOD_TEXT_WINDOW, 0},
    {"SYS:TASKS", MOD_MANAGER, 0}, {"SYS:SNAKE", MOD_SNAKE, 0},
    {"SYS:SETTINGS", MOD_SYSTEM, UTIL_SETTINGS}, {"SYS:MONITOR", MOD_SYSTEM, UTIL_MONITOR},
    {"SYS:DISK", MOD_SYSTEM, UTIL_DISK}, {"SYS:INSTALL", MOD_SYSTEM, UTIL_INSTALL},
    {"SYS:CALC", MOD_CALC, 1},
    {"SYS:VIEWER", MOD_BITMAP, 1},
    {"SYS:ARCHIVE", MOD_ARCHIVE, UTIL_ARCHIVE}, {"SYS:BACKUP", MOD_ARCHIVE, UTIL_BACKUP},
};

static char description[SECTOR_BYTES + 1];
static char *fields[FIELDS];
static u16 catalog;

static u8 equivalent(const char *a, const char *b)
{
    while (*a && lower(*a) == lower(*b)) {
        ++a;
        ++b;
    }
    return !*a && !*b;
}

static u8 id_ok(const char *id)
{
    u8 n = 0;
    for (; *id; ++id) {
        if (++n > 8 || !((*id >= 'A' && *id <= 'Z') || (*id >= '0' && *id <= '9') || *id == '_'))
            return 0;
    }
    return n != 0;
}

static u8 executable(const char *name, const char *suffix)
{
    if (!fs_name(name))
        return 0;
    while (*name && *name != '.')
        ++name;
    return text_equal(name, suffix);
}

static u8 local_program(const char *name)
{
    return executable(name, ".DNA") || executable(name, ".DNX");
}

static u16 parse(u16 folder, const char *id, const char *filename, VolumeRequest *info)
{
    u16 status = v2_named(folder, filename, V2_FIND, info);
    if (status)
        return status;
    status = v2_small(info, abi_mailbox.buffer.bytes, SECTOR_BYTES);
    if (status)
        return status;
    memcpy(description, abi_mailbox.buffer.bytes, info->bytes);
    description[info->bytes] = 0;
    static const u8 limits[FIELDS] = {4, 8, 36, 36, 20, 54, 64, 34, 12, 8};
    char *line = description;
    char *end = description + info->bytes;
    for (u8 i = 0; i < FIELDS; ++i) {
        fields[i] = line;
        while (line < end && *line != '\n') {
            if ((u8)*line < ' ' || *line == 127 || line - fields[i] == limits[i])
                return DN_FORMAT;
            ++line;
        }
        if (line == end || line == fields[i])
            return DN_FORMAT;
        *line++ = 0;
    }
    if (line != end || !text_equal(fields[SIGNATURE], "APP1") ||
        !id_ok(fields[ID]) || !text_equal(fields[ID], id) ||
        (!text_equal(fields[NEEDS], "-") && !id_ok(fields[NEEDS])))
        return DN_FORMAT;
    return DN_OK;
}

static u16 folder(const char *name, u16 parent, u16 *id)
{
    VolumeRequest item;
    u16 status = v2_named(parent, name, V2_FIND, &item);
    if (status)
        return status;
    if (item.kind != V2_DIRECTORY)
        return DN_FORMAT;
    *id = item.id;
    return DN_OK;
}

static u16 mount(void)
{
    u16 status = volume_call(V2_MOUNT, 0);
    return status ? status : folder("APPS", 0, &catalog);
}

static u16 target(u16 parent, RegistryLaunch *result)
{
    const char *name = fields[EXECUTABLE];
    for (u8 i = 0; i < sizeof(trusted) / sizeof(trusted[0]); ++i) {
        if (text_equal(name, trusted[i].name)) {
            result->target = REG_WINDOW;
            result->window = trusted[i].module;
            result->utility = trusted[i].utility;
            return DN_OK;
        }
    }
    u8 device = !memcmp(name, "FD0:", 4) ? FD0_VOLUME :
                !memcmp(name, "FD1:", 4) ? FD1_VOLUME :
                !memcmp(name, "CF:", 3) ? PRIMARY : 255;
    if (device != 255) {
        name += device == PRIMARY ? 3 : 4;
        if (!executable(name, ".DNA") && !executable(name, ".DNX"))
            return DN_FORMAT;
        u16 status = fs_mount(device);
        if (!status)
            status = fs_lookup(device, name, &result->file);
        if (status)
            return status;
        if (result->file.file.type != FT_APP && result->file.file.type != FT_GAME)
            return DN_DENIED;
        result->target = REG_LEGACY;
        return DN_OK;
    }
    if (!local_program(name))
        return DN_FORMAT;
    VolumeRequest file;
    u16 status = v2_named(parent, name, V2_FIND, &file);
    if (status)
        return status;
    if (executable(name, ".DNX")) {
        if (file.kind != V2_FILE || file.bytes < 24 || file.bytes > BANK_BYTES)
            return DN_FORMAT;
        result->target = REG_LEGACY;
        return fs_ref_id(PRIMARY,file.id,&result->file);
    }
    if (file.kind != V2_FILE || file.bytes < 6 || file.bytes > SECTOR_BYTES)
        return DN_FORMAT;
    result->target = REG_LOCAL;
    result->local = file.id;
    return DN_OK;
}

static u16 dependencies(const char *initial)
{
    char required[NAME_CAP];
    text_copy(required, initial, sizeof(required));
    for (u8 depth = 0; depth < 8; ++depth) {
        if (text_equal(required, "-"))
            return DN_OK;
        u16 parent;
        VolumeRequest info;
        u16 status = folder(required, catalog, &parent);
        if (!status)
            status = parse(parent, required, "APP.INF", &info);
        if (!status) {
            RegistryLaunch entry;
            status = target(parent, &entry);
        }
        if (status)
            return status;
        text_copy(required, fields[NEEDS], sizeof(required));
    }
    return DN_FORMAT;
}

static u8 matches(const char *name)
{
    if (equivalent(name, fields[ID]) || equivalent(name, fields[TITLE_RU]) ||
        equivalent(name, fields[TITLE_EN]))
        return 1;
    const char *start = fields[ALIASES];
    const char *p = start;
    for (; *p; ++p) {
        if (*p != ',')
            continue;
        fields[ALIASES][p - fields[ALIASES]] = 0;
        u8 same = equivalent(start, name);
        fields[ALIASES][p - fields[ALIASES]] = ',';
        if (same)
            return 1;
        start = p + 1;
    }
    return equivalent(name, start);
}

static u16 browse(RegistryLaunch *result)
{
    u16 status = mount(), found = 0;
    if (status)
        return status;
    VolumeRequest app = {.parent = catalog};
    while (!(status = volume_call(V2_NEXT, &app))) {
        VolumeRequest info;
        if (app.kind != V2_DIRECTORY || parse(app.id, app.name, "APP.INF", &info))
            continue;
        if (result && !matches(result->name))
            continue;
        RegistryLaunch candidate = {0};
        status = target(app.id, &candidate);
        if (result) {
            if (status)
                return status;
            if (found++)
                return DN_EXISTS;
            status = dependencies(fields[NEEDS]);
            if (status)
                return status;
            if (candidate.target==REG_LEGACY && candidate.file.file.parent) {
                VolumeRequest current={.id=candidate.file.file.id};
                status=volume_call(V2_GET,&current);
                if (!status) status=package_call(PKG_CHECK,&current);
                if (status) return status;
            }
            candidate.name = result->name;
            *result = candidate;
        } else if (!status && (candidate.target == REG_LOCAL || candidate.utility ||
                   candidate.window == MOD_STUDIO || executable(fields[EXECUTABLE], ".DNX"))) {
            if (candidate.target == REG_WINDOW)
                ui_line(fields[TITLE_RU]);
            else {
                ui_text(fields[ID]);
                ui_text("  ");
                ui_line(fields[system_locale ? TITLE_EN : TITLE_RU]);
            }
        }
        keyboard_sample();
    }
    if (status != DN_MISSING)
        return status;
    return !result || found ? DN_OK : DN_MISSING;
}

static u16 read_script(VolumeRequest *script)
{
    if (executable(script->name, ".DNX"))
        return package_call(PKG_CHECK,script);
    u16 status = v2_small(script, abi_mailbox.buffer.bytes, SECTOR_BYTES);
    if (!status && (script->bytes < 6 || memcmp(abi_mailbox.buffer.bytes, "DNAP\1", 5)))
        status = DN_FORMAT;
    return status;
}

static u16 run(u16 id)
{
    VolumeRequest script = {.id = id};
    u16 status = volume_call(V2_GET, &script);
    if (!status)
        status = read_script(&script);
    if (!status)
        status = app_payload(script.name, abi_mailbox.buffer.bytes, script.bytes);
    if (!status) {
        running_app.file.id = id;
        running_app.file.type = 0;
        text_copy(running_app.file.name, script.name, NAME_CAP);
    }
    return status;
}

static u16 install(const char *id)
{
    u16 staged, downloads, parent;
    u16 status = folder("DOWNLOAD", 0, &downloads);
    if (!status)
        status = folder(id, downloads, &staged);
    VolumeRequest info, script;
    if (!status)
        status = parse(staged, id, "APP.INF", &info);
    if (status)
        return status;
    if (!local_program(fields[EXECUTABLE]) || text_equal(fields[NEEDS], id))
        return DN_DENIED;
    char program[NAME_CAP];
    text_copy(program, fields[EXECUTABLE], sizeof(program));
    status = dependencies(fields[NEEDS]);
    if (!status)
        status = v2_named(staged, program, V2_FIND, &script);
    if (!status)
        status = read_script(&script);
    if (status)
        return status;
    VolumeRequest space, new_dir;
    status = volume_call(V2_INFO, &space);
    if (status)
        return status;
    if (!space.flags || space.offset < (script.bytes+511)/512+1 || space.parent<3)
        return !space.flags ? DN_READ_ONLY : DN_FULL;
    status = v2_named(catalog, id, V2_MKDIR, &new_dir);
    if (status)
        return status;
    parent = new_dir.id;
    if (executable(program, ".DNX")) {
        PackageCopy copy = {.parent=parent,.source=script};
        status = package_call(PKG_COPY,&copy);
    } else {
        status = v2_store(parent, program, abi_mailbox.buffer.bytes, script.bytes, 0);
    }
    if (!status)
        status = parse(staged, id, "APP.INF", &info);
    if (!status)
        status = v2_store(parent, "APP.INF", abi_mailbox.buffer.bytes, info.bytes, 0);
    if (!status)
        return DN_OK;
    VolumeRequest stored;
    if (!v2_named(parent, program, V2_FIND, &stored))
        volume_call(V2_REMOVE, &stored);
    new_dir.id = parent;
    volume_call(V2_REMOVE, &new_dir);
    return status;
}

static u16 unused(const char *id)
{
    VolumeRequest app = {.parent = catalog};
    u16 status;
    while (!(status = volume_call(V2_NEXT, &app))) {
        VolumeRequest info;
        if (app.kind != V2_DIRECTORY || text_equal(app.name, id))
            continue;
        status = parse(app.id, app.name, "APP.INF", &info);
        if (status && status != DN_MISSING)
            return status;
        if (!status && text_equal(fields[NEEDS], id))
            return DN_DENIED;
    }
    return status == DN_MISSING ? DN_OK : status;
}

enum Change { INSTALL, ENABLE, DISABLE, REMOVE, ASK_REMOVE };

static u16 change(u8 action, const char *id)
{
    if (action == INSTALL)
        return install(id);
    u16 parent;
    u16 status = folder(id, catalog, &parent);
    if (status)
        return status;
    VolumeRequest info;
    const char *from = action == ENABLE ? "APP.OFF" : "APP.INF";
    status = parse(parent, id, from, &info);
    u8 disabled = 0;
    if (status == DN_MISSING && (action == REMOVE || action == ASK_REMOVE)) {
        status = parse(parent, id, "APP.OFF", &info);
        disabled = !status;
    }
    if (status)
        return status;
    if (!local_program(fields[EXECUTABLE]))
        return DN_DENIED;
    char program[NAME_CAP];
    text_copy(program, fields[EXECUTABLE], sizeof(program));
    VolumeRequest payload;
    if (action == ENABLE) {
        status = v2_named(parent, program, V2_FIND, &payload);
        if (!status)
            status = read_script(&payload);
        if (!status)
            status = dependencies(fields[NEEDS]);
    } else {
        status = unused(id);
    }
    if (status || action == ASK_REMOVE)
        return status;
    if (!disabled) {
        text_copy(info.name, action == ENABLE ? "APP.INF" : "APP.OFF", sizeof(info.name));
        status = volume_call(V2_RENAME, &info);
    }
    if (status || action != REMOVE)
        return status;
    status = v2_named(parent, program, V2_FIND, &payload);
    if (!status && app_active() && !running_app.file.type && running_app.file.id == payload.id)
        return DN_BUSY;
    if (!status)
        status = volume_call(V2_REMOVE, &payload);
    if (status && status != DN_MISSING)
        return status;
    status = volume_call(V2_REMOVE, &info);
    if (!status) {
        VolumeRequest app = {.id = parent};
        status = volume_call(V2_REMOVE, &app);
        if (status == DN_DENIED)
            status = DN_OK; /* Leave unrelated files in the application directory. */
    }
    return status;
}

static u16 command(const char *line)
{
    static const char *const verbs[][2] = {
        {"установи программу", "install program"}, {"зарегистрируй программу", "register program"},
        {"сними регистрацию", "unregister program"}, {"подтверди удаление", "confirm removal"},
        {"удали программу", "uninstall program"},
    };
    for (u8 op = 0; op < sizeof(verbs) / sizeof(verbs[0]); ++op) {
        const char *name = tool_arg(line, verbs[op][0]);
        if (!name)
            name = tool_arg(line, verbs[op][1]);
        if (!name)
            continue;
        char id[NAME_CAP];
        const char *end = tool_name(name, id);
        if (!end || *end || !id_ok(id))
            return DN_INVALID;
        u16 status = mount();
        if (!status)
            status = change(op, id);
        if (!status && op == ASK_REMOVE) {
            ui_text("Для удаления введите: Подтверди удаление ");
            ui_line(id);
        } else if (!status) {
            static const char *const done[] = {"Установлено.", "Зарегистрировано.", "Регистрация снята.", "Удалено."};
            ui_line(done[op]);
        }
        return status;
    }
    return DN_UNHANDLED;
}

static u16 describe(const char *name)
{
    u16 status = mount();
    if (status)
        return status;
    VolumeRequest app = {.parent = catalog};
    u16 found = 0;
    while (!(status = volume_call(V2_NEXT, &app))) {
        VolumeRequest info;
        if (app.kind != V2_DIRECTORY || parse(app.id, app.name, "APP.INF", &info) || !matches(name))
            continue;
        ++found;
        /* SYS identifiers and aliases stay valid for commands and on disk. */
        RegistryLaunch system = {0};
        if (!memcmp(fields[EXECUTABLE], "SYS:", 4) &&
            !target(app.id, &system) && system.utility) {
            ui_line(fields[TITLE_RU]);
            ui_line(fields[ROLE]);
            ui_text("Запусти программу ");
            ui_line(fields[TITLE_RU]);
            ui_text("Форматы  ");
            ui_line(fields[FORMATS]);
            ui_text("Версия  ");
            ui_line(fields[VERSION]);
            continue;
        }
        ui_text(fields[ID]);
        ui_text("  ");
        ui_line(fields[system_locale ? TITLE_EN : TITLE_RU]);
        ui_line(fields[ROLE]);
        ui_text("Путь  ");
        ui_line(fields[EXECUTABLE]);
        ui_text("Команды  ");
        ui_line(fields[ALIASES]);
        ui_text("Форматы  ");
        ui_line(fields[FORMATS]);
        ui_text("Версия  ");
        ui_line(fields[VERSION]);
    }
    return status != DN_MISSING ? status : found ? DN_OK : DN_MISSING;
}

static u16 utility(RegistryLaunch *entry)
{
    static const struct { const char *name, *id; } names[] = {
        {"калькулятор", "CALC"}, {"настройки", "SETTINGS"}, {"монитор", "MONITOR"},
        {"дисковая утилита", "DISK"}, {"установщик", "INSTALL"}, {"архиватор", "ARCHIVE"},
        {"копии", "BACKUP"}, {"просмотр изображений", "VIEWER"}
    };
    for (u8 i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        if (!equivalent(entry->name, names[i].name) && !equivalent(entry->name, names[i].id))
            continue;
        u16 parent;
        VolumeRequest info;
        u16 status = mount();
        if (!status) status = folder(names[i].id, catalog, &parent);
        if (!status) status = parse(parent, names[i].id, "APP.INF", &info);
        if (status) return status;
        if (!matches(entry->name) || memcmp(fields[EXECUTABLE], "SYS:", 4) ||
            !text_equal(fields[EXECUTABLE] + 4, names[i].id))
            return DN_UNHANDLED;
        status = target(parent, entry);
        return status ? status : dependencies(fields[NEEDS]);
    }
    return DN_UNHANDLED;
}

u16 module_main(u16 op, void *args)
{
    switch (op) {
    case REG_LIST: return browse(0);
    case REG_UTILITY: return utility(args);
    case REG_FIND: return browse(args);
    case REG_SCRIPT: return run(*(u16 *)args);
    case REG_COMMAND: return command(args);
    case REG_DESCRIBE: return describe(args);
    default: return DN_INVALID;
    }
}
