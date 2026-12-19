#include "fs_layout.h"
#include "tools_ui.h"
#include "v2_file.h"
#include "window.h"

typedef struct {
    const char *name, *alias, *canonical;
} FolderName;

static const FolderName names[] = {
    {"СИСТЕМА", "SYSTEM", "SYSTEM"}, {"БИБЛИОТЕКИ", "LIB", "LIB"},
    {"ДРАЙВЕРЫ", "DRIVERS", "DRIVERS"}, {"НАСТРОЙКИ", "CONFIG", "CONFIG"},
    {"СЛУЖБЫ", "SERVICES", "SERVICES"}, {"ПРИЛОЖЕНИЯ", "APPS", "APPS"},
    {"ИГРЫ", "GAMES", "GAMES"}, {"ПОЛЬЗОВАТЕЛЬ", "USER", "USER"},
    {"ДОКУМЕНТЫ", "DOCS", "DOCS"}, {"ИЗОБРАЖЕНИЯ", "IMAGES", "IMAGES"},
    {"МУЗЫКА", "MUSIC", "MUSIC"}, {"ВИДЕО", "VIDEO", "VIDEO"},
    {"ПРЕЗЕНТАЦИИ", "PRESENTATIONS", "PRESENT"}, {"СЛОВАРИ", "DICT", "DICT"},
    {"ЗНАНИЯ", "KNOWLEDGE", "KNOW"}, {"НАВЫКИ", "SKILLS", "SKILLS"},
    {"ПАМЯТЬ", "MEMORY", "MEMORY"}, {"ВРЕМЕННЫЕ", "TEMP", "TEMP"},
    {"БУФЕР", "CLIPBOARD", "CLIP"}, {"ЗАГРУЗКИ", "DOWNLOAD", "DOWNLOAD"},
    {"КОПИИ", "BACKUP", "BACKUP"}, {"СЕТЬ", "NET", "NET"}, {"ОБМЕН", "SHARE", "SHARE"},
};

static u16 component(u8 device, VolumeRequest *item, const char *part)
{
    u16 status = DN_MISSING;
    if (fs_name(part)) {
        text_copy(item->name, part, sizeof(item->name));
        status = volume_on(device, V2_FIND, item);
        if (status != DN_MISSING)
            return status;
    }
    for (u8 i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        const FolderName *known = &names[i];
        if (!text_equal(known->name, part) && !text_equal(known->alias, part))
            continue;
        if (text_equal(known->canonical, part))
            break;
        text_copy(item->name, known->canonical, sizeof(item->name));
        return volume_on(device, V2_FIND, item);
    }
    return status;
}

static u16 walk(LayoutPath *query, const char *path)
{
    VolumeRequest item = {.id = query->root, .kind = V2_DIRECTORY};
    if (*path == '/') {
        item.id = 0;
        ++path;
    }
    while (*path) {
        char segment[16];
        u8 n = 0;
        while (*path && *path != '/') {
            if (n == sizeof(segment) - 1)
                return DN_INVALID;
            segment[n++] = upper(*path++);
        }
        if (!n || item.kind != V2_DIRECTORY)
            return DN_INVALID;
        segment[n] = 0;
        item.parent = item.id;
        u16 status = component(query->device, &item, segment);
        if (status)
            return status;
        if (*path && !*++path && item.kind != V2_DIRECTORY)
            return DN_INVALID;
    }
    query->item = item;
    return DN_OK;
}

static const char *root_alias(const char *path)
{
    static const struct { const char *ru, *en, *path; } roots[] = {
        {"мои документы", "my documents", "/USER/DOCS"},
        {"документы", "documents", "/USER/DOCS"},
        {"изображения", "images", "/USER/IMAGES"},
        {"музыку", "music", "/USER/MUSIC"},
        {"игры", "games", "/GAMES"},
        {"видео", "videos", "/USER/VIDEO"},
        {"презентации", "presentations", "/USER/PRESENT"},
        {"загрузки", "downloads", "/DOWNLOAD"},
        {"мои файлы", "my files", "/USER"},
    };
    for (u8 i = 0; i < sizeof(roots) / sizeof(roots[0]); ++i)
        if (tool_word(path, roots[i].ru) || tool_word(path, roots[i].en))
            return roots[i].path;
    return path;
}

static u16 resolve(LayoutPath *query)
{
    VolumeRequest info;
    u16 status = volume_on(query->device, V2_MOUNT, &info);
    if (status)
        return status;
    const char *path = root_alias(query->path);
    status = walk(query, path);
    if (status != DN_MISSING || query->root || query->device != PRIMARY)
        return status;
    const char *p = *path == '/' ? path + 1 : path;
    if (lower(p[0]) == 'д' && lower(p[1]) == 'о' && lower(p[2]) == 'к' && lower(p[3]) == 'и' &&
        (!p[4] || p[4] == '/')) {
        status = walk(query, "/USER/DOCS");
        if (!status && p[4]) {
            LayoutPath alias = {.root = query->item.id};
            const char *leaf = p + 5;
            status = walk(&alias, leaf);
            if (status == DN_MISSING && tool_word(leaf, "справка.ткс"))
                status = walk(&alias, "README.TXT");
            if (!status)
                query->item = alias.item;
        }
        return status;
    }
    static const char docs[] = "user/docs";
    u8 i = 0;
    while (docs[i] && lower(p[i]) == (u8)docs[i])
        ++i;
    if (docs[i] || (p[i] && p[i] != '/'))
        return status;
    u16 previous = walk(query, "/ДОКИ");
    if (previous || !p[i])
        return previous;
    LayoutPath legacy = {.path = p + i + 1, .root = query->item.id};
    status = walk(&legacy, legacy.path);
    if (!status)
        query->item = legacy.item;
    return status;
}

static u16 package(LayoutPath *query)
{
    u16 status = resolve(query);
    if (status == DN_MISSING && *query->path != '/') {
        LayoutPath games = {.device = query->device};
        status = walk(&games, "/GAMES");
        if (!status) {
            query->root = games.item.id;
            status = walk(query, query->path);
        }
    }
    if (status)
        return status;
    if (query->item.kind != V2_FILE)
        return DN_INVALID;
    return volume_on(query->device, V2_EXTENT, &query->item);
}

static u16 search(const char *arg)
{
    char query[NAME_CAP];
    if (text_length(arg) >= sizeof(query))
        return DN_INVALID;
    text_copy(query, arg, sizeof(query));
    WindowStart start = {.module = MOD_SEARCH, .mode = WIN_LANGUAGE, .file = query};
    return window_request(WIN_START, &start);
}

static u16 create(const char *name, u8 directory)
{
    char path[LINE_MAX + 1], leaf[NAME_CAP];
    text_copy(path, name, sizeof(path));
    char *split = 0;
    for (char *p = path; *p; ++p)
        if (*p == '/')
            split = p;
    if (!split)
        return DN_UNHANDLED;
    const char *end = tool_name(split + 1, leaf);
    if (!end || *end)
        return DN_NAME_LIMIT;
    *split = 0;
    LayoutPath parent = {.path = path};
    u16 status = resolve(&parent);
    if (status)
        return status;
    if (parent.item.kind != V2_DIRECTORY)
        return DN_INVALID;
    VolumeRequest child;
    if (directory)
        status = v2_named(parent.item.id, leaf, V2_MKDIR, &child);
    else
        status = v2_store(parent.item.id, leaf, 0, 0, 0);
    if (!status) {
        ui_line(directory ? "Каталог создан." : "Файл создан.");
        if (window_active) {
            WindowFile folder = {.id = parent.item.id, .device = WINDOW_DATA};
            WindowStart start = {.module = MOD_FILES, .mode = WIN_LANGUAGE, .file = &folder};
            status = window_request(WIN_START, &start);
        }
    }
    return status;
}

static u16 line(const char *line)
{
    const char *new_file = tool_arg(line, "создай файл");
    if (!new_file)
        new_file = tool_arg(line, "create file");
    if (new_file)
        return create(new_file, 0);
    const char *new_dir = tool_arg(line, "создай каталог");
    if (!new_dir)
        new_dir = tool_arg(line, "mkdir");
    if (new_dir)
        return create(new_dir, 1);
    const char *edit = tool_arg(line, "редактируй файл");
    if (!edit)
        edit = tool_arg(line, "edit file");
    const char *arg = tool_arg(line, "покажи");
    if (!arg)
        arg = tool_arg(line, "открой");
    if (!arg)
        arg = tool_arg(line, "show");
    if (!arg)
        arg = tool_arg(line, "open");
    if (!arg)
        arg = edit;
    if (!arg) {
        arg = tool_arg(line, "найди");
        if (!arg) arg = tool_arg(line, "find");
        if (!arg) return DN_UNHANDLED;
        const char *pattern = tool_arg(arg, "файл");
        if (!pattern) pattern = tool_arg(arg, "файлы");
        if (!pattern) pattern = tool_arg(arg, "file");
        if (!pattern) pattern = tool_arg(arg, "files");
        if (pattern) arg = pattern;
        return arg && *arg ? search(arg) : DN_UNHANDLED;
    }
    const char *object = tool_arg(arg, "каталог");
    if (!object)
        object = tool_arg(arg, "папку");
    if (!object)
        object = tool_arg(arg, "файл");
    if (!object)
        object = tool_arg(arg, "file");
    if (!object)
        object = tool_arg(arg, "folder");
    if (object)
        arg = object;
    if (!*arg)
        return DN_UNHANDLED;
    if (tool_word(arg, "ide/cf") || tool_word(arg, "cf/ide"))
        return DN_UNHANDLED;
    const char *scan = arg;
    while (*scan && *scan != '/')
        ++scan;
    const char *path = root_alias(arg);
    if (!*scan && !object && path == arg)
        return DN_UNHANDLED;
    LayoutPath query = {.path = path};
    u16 status = resolve(&query);
    if (status)
        return status;
    u8 folder = query.item.kind == V2_DIRECTORY;
    WindowFile file = {.id = query.item.id, .parent = query.item.parent,
                       .device = WINDOW_DATA, .view = !folder && !edit};
    WindowStart window = {.module = folder ? MOD_FILES :
                                     bitmap_name(query.item.name) ? MOD_BITMAP : MOD_TEXT_WINDOW,
                          .mode = WIN_LANGUAGE, .file = &file};
    return window_request(WIN_START, &window);
}

u16 module_main(u16 op, void *arg)
{
    if (op == LAYOUT_FIND)
        return resolve(arg);
    if (op == LAYOUT_PACKAGE)
        return package(arg);
    if (op == LAYOUT_LINE)
        return line(arg);
    return DN_INVALID;
}
