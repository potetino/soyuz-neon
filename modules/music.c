#include "music.h"
#include "dialogue.h"
#include "desk.h"
#include "track_lengths.h"
#include "tools_ui.h"
#include "v2_file.h"

#define PAGES (V2_MAX_SLOTS / MUSIC_ROWS)
typedef struct {
    char name[NAME_CAP];
    u32 bytes;
} Track;

/* The id immediately before each group of eight playable files. Lazy indexing
   keeps the first page cheap and avoids rescanning from the root on every turn. */
static u16 queue_page, failed_at, duration, elapsed;
static u8 queue_row;
static MusicRoot root;
static u16 page, after[PAGES], indexed;
static u8 browsing;
static Track tracks[MUSIC_ROWS], pending[MUSIC_ROWS];
static u8 count, selected, more, play_capable;
static const char *notice;

/* Shared by the browser, continuous queue and direct filename commands. */
static const char *extension(const char *name)
{
    while (*name && *name != '.') ++name;
    return *name ? name + 1 : name;
}

static u16 format(const char *name)
{
    const char *ext = extension(name);
    if (text_equal(ext, "PSG")) return MUSIC_PSG;
    if (text_equal(ext, "MID") || text_equal(ext, "MOD") ||
        text_equal(ext, "STM") || text_equal(ext, "S3M") ||
        text_equal(ext, "XM") || text_equal(ext, "IT")) return MUSIC_PLAY;
    return DN_INVALID;
}

/* Resolve once per song. Streaming stays in the ARGON bank. */
static u16 open_file(MusicFile *track)
{
    u16 type = format(track->name);
    u8 psg = type == MUSIC_PSG;
    if (!psg && type != MUSIC_PLAY) return DN_INVALID;
    if (!psg && !track->play) return DN_UNSUPPORTED;
    VolumeRequest file;
    MusicRoot live;
    u16 status = module_call(MOD_MUSIC_DIR, DIR_GET, &live);
    if (status) return status;
    if (live.serial != root.serial || live.folder != root.folder) return DN_STALE;
    file.parent = live.folder;
    track->device = live.device;
    text_copy(file.name, track->name, NAME_CAP);
    status = volume_on(live.device, V2_FIND, &file);
    if (status) return status;
    if (file.kind != V2_FILE || file.bytes <= PSG_HEADER ||
        (!psg && file.bytes > 8UL * 1024 * 1024)) return DN_FORMAT;
    duration = elapsed = 0;
    for (u8 i = 0; lengths[i].bytes; ++i)
        if (file.bytes == lengths[i].bytes && file.crc == lengths[i].crc) {
            duration = lengths[i].seconds;
            break;
        }
    track->id = file.id;
    track->crc = file.crc;
    track->bytes = file.bytes;
    return type;
}

static u8 playable(const VolumeRequest *item)
{
    if (item->kind != V2_FILE) return 0;
    u16 type = format(item->name);
    return type == MUSIC_PSG || (play_capable && type == MUSIC_PLAY);
}

static u16 scan(u16 wanted)
{
    if (wanted >= PAGES) return DN_MISSING;
    u16 block = wanted < indexed ? wanted : indexed;
    VolumeRequest entry = {.parent = root.folder, .id = after[block]};
    u16 status;
    u8 n = 0, another = 0;
    while (!(status = volume_on(root.device, V2_NEXT, &entry))) {
        keyboard_sample();
        if (!playable(&entry)) continue;
        if (n == MUSIC_ROWS) {
            if (block == wanted) {
                another = 1;
                break;
            }
            ++block;
            n = 0;
        }
        if (block == wanted) {
            text_copy(pending[n].name, entry.name, NAME_CAP);
            pending[n].bytes = entry.bytes;
        }
        if (++n == MUSIC_ROWS && block + 1 < PAGES) {
            after[block+1] = entry.id;
            if (indexed <= block) indexed = block+1;
        }
    }
    if (status && status != DN_MISSING) return status;
    if (block != wanted || !n) return DN_MISSING;
    memcpy(tracks, pending, sizeof(tracks));
    count = n;
    selected = 0;
    page = wanted;
    more = another;
    notice = 0;
    return DN_OK;
}

static void refresh(u16 op)
{
    MusicRoot dir;
    count = selected = page = indexed = more = browsing = 0;
    u16 status = module_call(MOD_MUSIC_DIR, op, &dir);
    notice = "Нет доступа. Выберите папку или диск.";
    if (!status) {
        root = dir;
        if (scan(0) == DN_MISSING) notice = "В папке нет музыки. Выберите другую папку.";
    }
}

/* Button positions are inside the border. Hit-testing uses the same table. */
static const struct {
    u8 row, column, key;
    const char *label;
} buttons[] = {
    {15, 1, KEY_ENTER, "[ВК Играть]"}, {15, 14, '2', "[2 Стоп]"},
    {15, 24, KEY_LEFT, "[< Стр.]"}, {15, 34, KEY_RIGHT, "[Стр. >]"},
    {15, 44, '7', "[7 Папки]"},
    {24, 1, '3', "[3 Опрос модема]"}, {24, 19, '4', "[4 Часы ЭВМ]"},
    {24, 33, '5', "[5 Отключить TCP]"}
};
#define BUTTONS (sizeof(buttons) / sizeof(buttons[0]))

static void field(char *line, u8 at, const char *s)
{
    while (*s && at < WINDOW_INSIDE) line[at++] = *s++;
}

static void blank(char *line)
{
    memset(line, ' ', WINDOW_INSIDE);
    line[WINDOW_INSIDE] = 0;
}

static void number(char *end, u32 value)
{
    do {
        *--end = '0' + value % 10;
        value /= 10;
    } while (value);
}

static void controls(u8 row, const char *commands, u8 connected)
{
    char line[WINDOW_INSIDE + 1];
    if (window_active == WIN_MANUAL) {
        blank(line);
        for (u8 i = 0; i < BUTTONS; ++i)
            if (buttons[i].row == row && (connected || buttons[i].key != '5'))
                field(line, buttons[i].column, buttons[i].label);
        if (row == 24 && !connected) field(line, 33, "УПР+ВК к командам");
        commands = line;
    }
    window_row(row, commands, UI_COMMAND, -1);
}

static void stamp(char *dest, u16 seconds)
{
    u16 minutes = seconds / 60;
    dest[0] = '0' + minutes / 10 % 10;
    dest[1] = '0' + minutes % 10;
    dest[2] = ':';
    dest[3] = '0' + seconds % 60 / 10;
    dest[4] = '0' + seconds % 10;
}

static void progress(void)
{
    char line[] = " Играет 00:00    Длительность ~00:00";
    stamp(line+8, elapsed);
    if (duration) stamp(line+31, duration);
    else line[13] = 0;
    window_row(14, line, UI_REPLY, -1);
}

static void draw(const MusicView *view)
{
    char line[WINDOW_INSIDE + 1];
    u8 manual = window_active == WIN_MANUAL;
    if (browsing) {
        module_call(MOD_MUSIC_DIR, DIR_DRAW, 0);
        goto network;
    }
    blank(line);
    field(line, 1, "МУЗЫКА");
    field(line, 9, root.caption);
    field(line, 42, "Страница");
    number(line+54, page+1);
    if (page) line[40] = '<';
    if (more) line[56] = '>';
    window_row(2, line, UI_COMMAND, -1);
    blank(line);
    if (view->song[0]) {
        field(line, 1, view->playing ? "Играет" : "Загрузка");
        field(line, 12, view->song);
        if (view->continuous) field(line, 50, "По кругу");
    } else if (manual) field(line, 1, "Щелчок по треку или ВК");
    else if (count) {
        field(line, 1, "Играй");
        field(line, 7, tracks[selected].name);
    }
    if (view->continuous) field(line, 30, "6 Все подряд");
    else if (manual) field(line, 30, "Стрелки влево/вправо листают");
    else if (more || page) {
        u16 next = more ? page+2 : page;
        field(line, 30, more ? "Далее     Страница" : "Ранее     Страница");
        number(line+50+(next >= 10)+(next >= 100), next);
    } else field(line, 30, "Список    Покажи треки");
    window_row(4, line, view->song[0] ? UI_QUESTION : UI_REPLY, -1);
    window_row(5, "   N    Имя файла         Формат        Размер     Статус", UI_COMMAND, -1);
    for (u8 i = 0; i < MUSIC_ROWS; ++i) {
        Track *t = &tracks[i];
        blank(line);
        if (i < count) {
            line[1] = i == selected ? '>' : ' ';
            line[3] = '1'+i;
            field(line, 8, t->name);
            const char *ext = extension(t->name);
            field(line, 26, text_equal(ext, "MID") ? "MIDI" : ext);
            number(line+42, t->bytes / 1024 + !!(t->bytes % 1024));
            field(line, 43, "КиБ");
            if (text_equal(t->name, view->song))
                field(line, 51, view->playing ? "Играет" : "Загрузка");
        }
        window_row(MUSIC_FIRST+i, !i && notice ? notice : line,
                   i == selected && count ? UI_QUESTION : UI_REPLY, -1);
    }
    if (view->playing && view->song[0]) progress();
    else window_row(14, " 6 Все подряд   |   Папка FD0:/   |   Папка /USER/MUSIC", UI_REPLY, -1);
    controls(15, " Играй 2  |  Стоп  |  Дальше  |  Список  |  Папки [7]", 1);
network:
    blank(line);
    field(line, 1, "СЕТЬ");
    field(line, 10, view->connected ? "TCP: открыт" :
                     view->dialing ? "TCP: подключение" : "TCP: закрыт");
    field(line, 34, view->busy ? "Запрос выполняется" : "Файлы   /NET/SHARE");
    window_row(17, line, UI_COMMAND, -1);
    if (!view->log) {
        window_row(19, manual ? " УПР+ВК   Вернуться к командам" :
                                " Подключение      Соединись IP:порт", UI_REPLY, -1);
        window_row(20, " Часы по TCP      Получить время с ЭВМ", UI_REPLY, -1);
        window_row(21, " Часы по SNTP     Время по сети", UI_REPLY, -1);
        window_row(22, " Обмен файлами    Прими файл / Отправь файл", UI_REPLY, -1);
        window_row(23, "", UI_REPLY, -1);
    }
    controls(24, view->connected ? " Получить время с ЭВМ   |   Отправь текст   |   Отключись" :
                                  " Модем    |    Время по сети    |    Справка", view->connected);
}

static u16 choose(MusicChoice *choice)
{
    u8 key = choice->key;
    const char *line = choice->line;
    if (key != MUSIC_ADVANCE && key != MUSIC_SKIP && (browsing || line || key == '7')) {
        u16 nav = module_call(MOD_MUSIC_DIR, DIR_CHOOSE, choice);
        if (nav == DIR_CHANGED || nav == DIR_RETURN || nav == DIR_BROWSING) {
            if (nav == DIR_CHANGED || (!browsing && nav == DIR_BROWSING))
                choice->play = MUSIC_STOP;
            browsing = nav == DIR_BROWSING;
            if (nav == DIR_CHANGED) refresh(DIR_GET);
            return DN_BUSY;
        }
        if (nav != DN_UNHANDLED) return nav;
    }
    if (key == '6' || key == MUSIC_ADVANCE || key == MUSIC_SKIP || (line &&
        (tool_word(line, "играть всю музыку") || tool_word(line, "играй всю музыку") ||
         tool_word(line, "играй всё") || tool_word(line, "играй все") ||
         tool_word(line, "играть всё") || tool_word(line, "играть все") ||
         tool_word(line, "играй все подряд") || tool_word(line, "play all")))) {
        if (key != MUSIC_SKIP) failed_at = 0;
        else if (!failed_at) failed_at = queue_page * MUSIC_ROWS + queue_row + 1;
        if (key != MUSIC_ADVANCE && key != MUSIC_SKIP) {
            refresh(DIR_GET);
            queue_page = queue_row = 0;
        } else {
            /* Browsing while listening must not move the queue cursor. */
            u16 err;
            if (page != queue_page && (err = scan(queue_page))) return err;
            if (++queue_row >= count) {
                queue_row = 0;
                queue_page = more ? page + 1 : 0;
                if (queue_page != page && (err = scan(queue_page))) return err;
            }
        }
        if (!count) return DN_MISSING;
        if (failed_at && queue_page * MUSIC_ROWS + queue_row + 1 == failed_at)
            return DN_FORMAT;
        selected = queue_row;
        text_copy(choice->name, tracks[selected].name, NAME_CAP);
        choice->play = 2;
        return DN_BUSY;
    }
    if (line) {
        if (tool_word(line, "список")) {
            refresh(DIR_GET);
            return DN_BUSY;
        }
        const char *arg = tool_arg(line, "страница");
        if (!arg) arg = tool_arg(line, "page");
        if (arg) {
            u16 p = 0;
            while (*arg) {
                if (*arg < '0' || *arg > '9' || p > PAGES) return DN_INVALID;
                p = p*10 + *arg++ - '0';
            }
            if (!p || p > PAGES) return DN_INVALID;
            u16 status = scan(p-1);
            return status ? status : DN_BUSY;
        }
        if (tool_word(line, "дальше")) key = KEY_DOWN;
        else if (tool_word(line, "назад")) key = KEY_UP;
        else if (tool_word(line, "следующая страница")) key = KEY_RIGHT;
        else if (tool_word(line, "предыдущая страница")) key = KEY_LEFT;
        else if (tool_word(line, "играй") || tool_word(line, "play")) key = KEY_ENTER;
        else {
            const char *number = tool_arg(line, "играй");
            if (!number) number = tool_arg(line, "play");
            if (!number || !number[0] || number[1] || *number < '1' || *number > '8')
                return DN_UNHANDLED;
            choice->row = MUSIC_FIRST + *number - '1';
        }
    }
    if (choice->row >= MUSIC_FIRST && choice->row < MUSIC_FIRST + MUSIC_ROWS) {
        if (choice->row >= MUSIC_FIRST + count) return DN_MISSING;
        selected = choice->row - MUSIC_FIRST;
        key = KEY_ENTER;
    }
    if (key == KEY_DOWN || key == KEY_RIGHT) {
        if (key == KEY_DOWN && selected + 1 < count) ++selected;
        else if (more) {
            u16 status = scan(page + 1);
            if (status) return status;
        }
    } else if (key == KEY_UP || key == KEY_LEFT) {
        if (key == KEY_UP && selected) --selected;
        else if (page) {
            u16 status = scan(page - 1);
            if (status) return status;
            if (key == KEY_UP && count) selected = count - 1;
        }
    } else if (key == KEY_ENTER) {
        if (!count) return DN_MISSING;
        text_copy(choice->name, tracks[selected].name, NAME_CAP);
        choice->play = 1;
    } else return DN_UNHANDLED;
    return DN_BUSY;
}

u16 module_main(u16 op, void *arg)
{
    if (op == MUSIC_TIME) {
        elapsed = (u16)arg;
        /* Background playback owns the clock, never another window's row 14. */
        if (window_app==MOD_ARGON && (window_active==WIN_LANGUAGE || window_active==WIN_MANUAL)
            && !chooser && !help_open && !browsing) progress();
        return DN_OK;
    }
    if (op == MUSIC_OPEN) return open_file(arg);
    if (op == MUSIC_LOAD) {
        play_capable = (u16)arg != 0;
        refresh(DIR_INIT);
    } else if (op == MUSIC_DRAW) draw(arg);
    else if (op == MUSIC_BUTTON) {
        const WindowEvent *e = arg;
        for (u8 i = 0; i < BUTTONS; ++i)
            if (buttons[i].row == e->row && e->col > buttons[i].column &&
                e->col <= buttons[i].column + text_length(buttons[i].label))
                return MUSIC_HIT | buttons[i].key;
    } else return choose(arg);
    return DN_OK;
}
