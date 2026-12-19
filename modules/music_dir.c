/* Music sources are session state. Keep only a drive and a path, never an
   executable instruction or a persistent file id in the language database. */
#include "music.h"
#include "tools_ui.h"

typedef struct { u8 device; char path[LINE_MAX+1]; } Location;
enum { CLOSED, DRIVES, FOLDERS };
static Location current, cursor, trial;
static char dirs[MUSIC_ROWS-2][NAME_CAP];
static u16 page;
static u8 mode, focus, rows, more;
static const char *warning;
static const char *const devices[] = {"IDE/CF", "FD0", "FD1"};

static void caption(char *out, u8 cap, const Location *where)
{
    const char *disk = devices[where->device];
    const char *s = where->path;
    text_copy(out,disk,cap);
    u8 start = text_length(disk);
    out[start++] = ':';
    u8 len = text_length(s);
    if (len >= cap - start) {
        out[start++] = '.';
        out[start++] = '.';
        s += len - (cap - start - 1);
    }
    text_copy(out+start,s,cap-start);
}

/* Always walk from the freshly mounted root. An exchanged floppy may have
   assigned an old directory number to an entirely different object. */
static u16 resolve(const Location *where, MusicRoot *out)
{
    VolumeRequest r;
    u16 status = volume_on(where->device,V2_MOUNT,&r);
    if (status) return status;
    u16 parent = 0;
    const char *s = where->path;
    while (*s) {
        while (*s == '/') ++s;
        if (!*s) break;
        u8 len = 0;
        while (*s && *s != '/') {
            if (len == NAME_CAP-1) return DN_NAME_LIMIT;
            r.name[len++] = upper(*s++);
        }
        r.name[len] = 0;
        if (!fs_name(r.name)) return DN_NAME_LIMIT;
        r.parent = parent;
        status = volume_on(where->device,V2_FIND,&r);
        if (status) return status;
        if (r.kind != V2_DIRECTORY) return DN_INVALID;
        parent = r.id;
    }
    out->folder = parent;
    out->serial = r.serial;
    out->device = where->device;
    caption(out->caption,sizeof(out->caption),where);
    return DN_OK;
}

static void reset(Location *p, u8 device)
{
    p->device = device;
    p->path[0] = '/';
    p->path[1] = 0;
}

static u16 append(Location *p, const char *name)
{
    u8 at = text_length(p->path);
    while (*name == '/') ++name;
    if (!*name) return DN_OK;
    if (at > 1 && at < LINE_MAX) p->path[at++] = '/';
    while (*name) {
        if (at >= LINE_MAX) return DN_NAME_LIMIT;
        char c = upper(*name++);
        if (c != '/' || p->path[at-1] != '/') p->path[at++] = c;
    }
    if (at > 1 && p->path[at-1] == '/') --at;
    p->path[at] = 0;
    return DN_OK;
}

static u16 select_path(void)
{
    MusicRoot info;
    u16 err = resolve(&trial,&info);
    if (err) return err;
    current = trial;
    mode = CLOSED;
    return DIR_CHANGED;
}

static u16 drives(void)
{
    mode = DRIVES;
    focus = current.device;
    rows = VOLUME_COUNT;
    more = 0;
    return DIR_BROWSING;
}

static u16 list(u16 wanted)
{
    MusicRoot info;
    u16 err = resolve(&trial,&info);
    if (err) return err;
    VolumeRequest item = {.parent = info.folder};
    u16 skip = wanted * (MUSIC_ROWS-2);
    u8 used = 0;
    /* Only one screenful of names is retained. On any scan error discard
       partial names and let the user select the drive again. */
    while (!(err = volume_on(info.device,V2_NEXT,&item))) {
        keyboard_sample();
        if (item.kind != V2_DIRECTORY) continue;
        if (skip) { --skip; continue; }
        if (used == MUSIC_ROWS-2) break;
        text_copy(dirs[used++],item.name,NAME_CAP);
    }
    if (err && err != DN_MISSING) { drives(); return err; }
    if (!used && wanted) return DN_MISSING;
    more = !err;
    cursor = trial;
    page = wanted;
    focus = wanted ? 2 : 0;
    rows = used+2;
    mode = FOLDERS;
    return DIR_BROWSING;
}

static u16 up(void)
{
    if (mode == DRIVES) { mode = CLOSED; return DIR_RETURN; }
    if (cursor.path[1] == 0) return drives();
    trial = cursor;
    u8 n = text_length(trial.path);
    while (n > 1 && trial.path[n-1] != '/') --n;
    trial.path[n > 1 ? n-1 : 1] = 0;
    return list(0);
}

static u16 enter(u8 index)
{
    if (index >= rows) return DN_MISSING;
    if (mode == DRIVES) reset(&trial,index);
    else {
        if (index == 1) return up();
        trial = cursor;
        if (!index) return select_path();
        u16 status = append(&trial,dirs[index-2]);
        if (status) return status;
    }
    return list(0);
}

static const char *drive(const char *s, u8 *device)
{
    static const struct { const char *word; u8 device; } names[] = {
        {"fd0",1},{"fd1",2},{"ide/cf",0},{"ide",0},{"cf",0},
        {"дискета 0",1},{"дискета 1",2},{"диск 0",1},{"диск 1",2},
        {"системный диск",0},{"дискета ноль",1},{"дискета один",2}
    };
    for (u8 i=0; i < sizeof(names)/sizeof(*names); ++i) {
        const char *p = s, *word = names[i].word;
        while (*word && lower(*p)==(u8)*word) { ++word; ++p; }
        if (*word || (*p && *p!=' ' && *p!=':' && *p!='/')) continue;
        if (*p==':') ++p;
        while (*p==' ') ++p;
        *device = names[i].device;
        return p;
    }
    return 0;
}

static u16 command(const MusicChoice *event)
{
    const char *s = event->line;
    u8 key = event->key;
    if (key=='7' || (s && (tool_word(s,"папки") || tool_word(s,"выбери папку") ||
        tool_word(s,"выбор папки") || tool_word(s,"выбери каталог") || tool_word(s,"покажи папки") ||
        tool_word(s,"каталог музыки") || tool_word(s,"источник") || tool_word(s,"folders")))) {
        if (key=='7' && mode) { mode = CLOSED; return DIR_RETURN; }
        return drives();
    }
    if (s) {
        const char *arg = tool_arg(s,"папка");
        if (!arg) arg = tool_arg(s,"папку");
        if (!arg) arg = tool_arg(s,"открой папку");
        if (!arg) arg = tool_arg(s,"открой каталог");
        if (!arg) arg = tool_arg(s,"выбери папку");
        if (!arg) arg = tool_arg(s,"выбери каталог");
        if (!arg) arg = tool_arg(s,"каталог");
        if (!arg) arg = tool_arg(s,"folder");
        u8 device;
        const char *tail = drive(arg ? arg : s,&device);
        if (tail || arg) {
            if (!tail && !*arg) return drives();
            if (tail) reset(&trial,device);
            else if (*arg=='/') reset(&trial,PRIMARY);
            else trial = mode == FOLDERS ? cursor : current;
            u16 err = append(&trial,tail ? tail : arg);
            if (err) return err;
            if (mode && tail && !*tail && !arg) return list(0);
            return select_path();
        }
    }
    if (!mode) return DN_UNHANDLED;
    if (s) {
        if (tool_word(s,"отмена") || tool_word(s,"список")) {
            mode = CLOSED;
            return DIR_RETURN;
        }
        if (tool_word(s,"выше") || tool_word(s,"назад")) return up();
        if (tool_word(s,"выбрать") || tool_word(s,"выбери") || tool_word(s,"здесь"))
            return enter(mode == DRIVES ? focus : 0);
        if (tool_word(s,"дальше")) key = KEY_RIGHT;
        else if (tool_word(s,"предыдущая страница")) key = KEY_LEFT;
        else {
            const char *name = tool_arg(s,"открой");
            if (!name) name = s;
            if (name[0]>='1' && name[0]<='8' && !name[1]) return enter(name[0]-'1');
            if (mode == FOLDERS && *name) {
                trial = cursor;
                u16 err = append(&trial,name);
                if (!err) return list(0);
            }
            return DN_INVALID;
        }
    }
    if (event->row >= MUSIC_FIRST && event->row < MUSIC_FIRST+MUSIC_ROWS)
        return enter(event->row-MUSIC_FIRST);
    if (key == KEY_ENTER) return enter(focus);
    if (key == KEY_DOWN && focus+1 < rows) ++focus;
    else if (key == KEY_UP && focus) --focus;
    else if ((key == KEY_DOWN || key == KEY_RIGHT) && more) {
        trial = cursor;
        return list(page+1);
    } else if (key == KEY_LEFT || key == KEY_UP) {
        if (mode == DRIVES || !page) return up();
        trial = cursor;
        return list(page-1);
    }
    return DIR_BROWSING;
}

static void draw(void)
{
    static const char *const volumes[] = {"Системный диск    IDE/CF","Дискета 0         FD0","Дискета 1         FD1"};
    char text[WINDOW_INSIDE+1];
    window_row(2," МУЗЫКА   /   Выбор папки",UI_COMMAND,-1);
    if (mode == DRIVES) text_copy(text,"Выберите носитель",sizeof(text));
    else caption(text,sizeof(text),&cursor);
    window_row(4,text,UI_QUESTION,-1);
    window_row(5,mode==DRIVES ? "   N    Носитель" : "   N    Действие или папка",UI_REPLY,-1);
    for (u8 i=0;i<MUSIC_ROWS;++i) {
        text[0]=0;
        if (i<rows) {
            text_copy(text,"   1    ",sizeof(text));
            text[1] = focus == i ? '>' : ' ';
            text[3] += i;
            text_copy(text+8,mode == DRIVES ? volumes[i] : !i ? "[ Выбрать эту папку ]" :
                       i == 1 ? "[ Выше ]" : dirs[i-2],sizeof(text)-8);
        }
        window_row(MUSIC_FIRST+i,text,i==focus ? UI_QUESTION : UI_REPLY,-1);
    }
    window_row(14,warning ? warning : more ? " Есть ещё папки. Дальше или стрелка вправо." :
        " Стрелки и ВК, щелчок мышью или номер строки",UI_REPLY,-1);
    window_row(15,window_active==WIN_MANUAL ? " [ВК Открыть]          [< Стр.]  [Стр. >]  [7 Отмена]" :
               " Открой ИМЯ    |    Выбрать    |    Выше    |    Отмена",UI_COMMAND,-1);
}

u16 module_main(u16 op, void *arg)
{
    if (op == DIR_INIT) {
        reset(&current,PRIMARY);
        text_copy(current.path,"/USER/MUSIC",sizeof(current.path));
        mode = CLOSED;
        u16 status = resolve(&current,arg);
        if (status != DN_MISSING) return status;
        reset(&current,PRIMARY);
        return resolve(&current,arg);
    }
    if (op == DIR_GET) return resolve(&current,arg);
    if (op == DIR_DRAW) { draw(); return DN_OK; }
    if (op != DIR_CHOOSE) return DN_INVALID;
    warning = 0;
    u16 status = command(arg);
    if (mode && status != DIR_BROWSING && status != DIR_CHANGED && status != DIR_RETURN) {
        warning = status == DN_NO_MEDIA || status == DN_TIMEOUT ? " Дискета не готова. Проверьте дисковод." :
                  " Папка недоступна. Выберите другую.";
        return DIR_BROWSING;
    }
    return status;
}
