#include "v2_file.h"
#include "dialogue.h"
#include "desk.h"
#include "native.h"
#include "system_tools.h"
#include "file_panel.h"
#include "archive.h"
#include "tools_ui.h"
#include "panel.h"

/* The application bank owns the model, cursor and unsaved edits. Only
   routing metadata moves. The most recently hidden window is always first. */
static Place held[3];
static u8 selected, drawn_count;
static const char *name(u8 id)
{
    switch(id) {
    case MOD_TEXT_WINDOW: return "Текстовый редактор";
    case MOD_FILES: return "Файловый менеджер";
    case MOD_ARGON: return "АРГОН   Музыка и сеть";
    case MOD_CALC: return "Калькулятор";
    case MOD_SYSTEM: return "Системные утилиты";
    case MOD_MANAGER: return "Менеджер приложений";
    case MOD_SEARCH: return "Поиск файлов";
    case MOD_STUDIO: return "Неон Си";
    case MOD_A2PICO: return "A2PICO";
    default: return "Приложение";
    }
}

static u8 find(u8 id)
{
    for (u8 i=0;i<parked;i++)
        if (held[i].id==id || held[i].parent==id) return i;
    return parked;
}

static u8 shared(u8 id)
{
    return id==MOD_ARGON || id==MOD_FILES || id==MOD_TEXT_WINDOW || id==MOD_CALC ||
           id==MOD_MANAGER || id==MOD_SEARCH || id==MOD_SYSTEM || id==MOD_STUDIO;
}

static u16 change(Switch *sw,u8 pop)
{
    u8 id=sw->target;
    u8 i=id?find(id):0;
    if (!pop && (!shared(sw->item.id) || (id && !shared(id)) ||
        (sw->item.id==MOD_FILES && module_call(MOD_FILES,WIN_SUSPEND,0)))) return DN_BUSY;
    Place next={0};
    if (i==parked) {
        if (pop || !sw->fresh) return DN_MISSING;
        if (CONTEXT_COUNT>=4 || parked>=3) return DN_BUSY;
        if (sw->item.parent==id) return DN_BUSY;
        if (id==MOD_SEARCH && find(MOD_FILES)<parked) return DN_BUSY;
        ++parked;
    } else {
        next=held[i];
        if (sw->file || (id && next.id!=id)) return DN_BUSY;
    }
    if (pop) {
        --parked;
        for (u8 j=i;j<parked;j++) held[j]=held[j+1];
    } else {
        while (i) { held[i]=held[i-1]; --i; }
        held[0]=sw->item;
    }
    parked_argon=find(MOD_ARGON)<parked;
    sw->item=next;
    return DN_OK;
}

static u16 menu(WindowEvent *e)
{
    u8 key=e->key, count=1+parked+transfer_active;
    if (!chooser) {
        selected=parked?1:0;
        chooser=1;
    } else {
        if (selected>=count) selected=0;
        if (key==KEY_ESCAPE || key==KEY_WINDOW_ABORT) return DN_CANCELLED;
        if (key=='0') return DN_DONE;
        if (key>='1' && key<'1'+count) { selected=key-'1'; key=KEY_ENTER; }
        if ((e->button&040) && e->row>=10 && e->row<10+count) {
            selected=e->row-10; key=KEY_ENTER;
        }
        if (key==KEY_ENTER) {
            e->next=selected>parked?MOD_ARGON:selected?held[selected-1].id:window_app;
            return DN_OK;
        }
        if (key==KEY_UP || key==KEY_LEFT) selected=selected?selected-1:count-1;
        else if (key==KEY_DOWN || key==KEY_RIGHT || key==KEY_TAB || key==KEY_TASKS)
            selected=selected+1<count ? selected+1 : 0;
        else if (key) return DN_UNHANDLED;
        else if (drawn_count==count) return DN_BUSY;
    }
    drawn_count=count;
    window_row(8,"  ЗАДАЧИ                Диалог   Фоновый монитор",UI_TASK_BAR,-1);
    window_row(9,"",UI_TASK_BODY,-1);
    for (u8 i=0;i<4;i++) {
        char line[WINDOW_INSIDE+1]="    1    ";
        if (i<count) {
            line[1]=i==selected?'>':' '; line[4]+=i;
            text_copy(line+9,i>parked?"Передача файлов   /   АРГОН":name(i?held[i-1].id:window_app),40);
        } else line[0]=0;
        window_row(10+i,line,i==selected?UI_TASK_FOCUS:UI_TASK_BODY,-1);
    }
    window_row(14,"",UI_TASK_BODY,-1);
    window_row(15,"  ВК выбрать   0 диалог   АР2 назад   1-4 или мышь",UI_TASK_BAR,-1);
    return DN_BUSY;
}

/* The labels are static for the life of the utility. Repaint on focus
   and after help, leaving only values to the disk checker on each tick. */
static void system_labels(void)
{
    switch (window_utility) {
    case UTIL_SETTINGS:
        section(2, " Настройки системы      |   ЧАСЫ И КАЛЕНДАРЬ");
        section(6, " УСТРОЙСТВА И ВВОД      |   ТЕКУЩИЕ ПАРАМЕТРЫ");
        section(14, " ИЗМЕНИТЬ               |   ПРИМЕРЫ КОМАНД");
        window_row(15, " Дата 2026-12-10    Время 14:30:00    Время авто", UI_REPLY, -1);
        window_row(16, " Язык русский       Раскладка лат     Мышь 2", UI_REPLY, -1);
        window_row(17, " Экран моно         Звук выкл         Мышь выкл", UI_REPLY, -1);
        window_row(20, " Часы и дата действуют до перезагрузки.", UI_REPLY, -1);
        section(22, " Сохрани настройки      |   Записать параметры на IDE/CF");
        break;
    case UTIL_MONITOR:
        section(2, " Системный монитор      |   ПАМЯТЬ И ПРОГРАММЫ");
        window_row(3, " Процессор                         Н1806ВМ2   8 МГц", UI_REPLY, -1);
        section(9, " НАКОПИТЕЛИ             |   СЕКТОР 512 БАЙТ");
        window_row(17, " Снимок на момент запроса.", UI_REPLY, -1);
        window_row(18, " Список задач доступен в менеджере приложений.", UI_REPLY, -1);
        section(22, " Обнови                 |   Перечитать данные");
        break;
    case UTIL_DISK:
        section(2, " Дисковая утилита       |   СИСТЕМНЫЙ ДИСК IDE/CF");
        window_row(4, " Каталоги и контрольные суммы файлов. Только чтение.", UI_REPLY, -1);
        section(7, " ХОД ПРОВЕРКИ           |   ОБЪЕКТЫ");
        section(15, " СОСТОЯНИЕ");
        section(22, " Проверь диск           |   ВК начать    АР2 прервать");
        break;
    case UTIL_INSTALL:
        section(2, " Менеджер установки     |   ПАКЕТ ПРОГРАММЫ");
        window_row(4, " APP.INF и DNA или DNX должны лежать в /DOWNLOAD/TEST.", UI_REPLY, -1);
        window_row(5, " TEST означает имя пакета. Ставьте только доверенные DNX.", UI_REPLY, -1);
        section(8, " ДЕЙСТВИЕ               |   ПРИМЕР КОМАНДЫ");
        window_row(10," Установка                  Установи программу TEST", UI_REPLY, -1);
        window_row(11," Отключить команды          Сними регистрацию TEST", UI_REPLY, -1);
        window_row(12," Включить команды           Зарегистрируй программу TEST", UI_REPLY, -1);
        section(15, " УДАЛЕНИЕ               |   ДВА ШАГА");
        window_row(17," 1. Запрос                  Удали программу TEST", UI_REPLY, -1);
        window_row(18," 2. Подтверждение           Подтверди удаление TEST", UI_REPLY, -1);
        section(22, " Выведи программы       |   Список в диалоге");
        break;
    }
}


static void files_footer(const FileFooter *info)
{
    u8 pending = info->pending;
    window_row(21, window_active == WIN_MANUAL ? "ТАБ панель  ВК открыть  ЗБ выше  1/2 диск   [Пробел поиск]" :
               "Открой USER   |   Назад   |   Найди README   |   Найди *.TXT", UI_REPLY, -1);
    window_row(22, "[3 Просмотр]  [4 Правка]  [5 Копия]  [6 Перенос]", UI_COMMAND, -1);
    if (pending == RENAME_FILE || pending == MAKE_DIR) {
        char line[WINDOW_INSIDE + 1];
        const char *label = pending == RENAME_FILE ? "Новое имя: " : "Имя каталога: ";
        u8 at = text_length(label);
        memcpy(line, label, at);
        text_copy(line + at, info->input, NAME_CAP);
        window_row(WINDOW_ACTIONS, line, UI_QUESTION, at + text_length(info->input));
        window_row(WINDOW_MESSAGE, "ВК подтвердить   АР2 отменить", UI_REPLY, -1);
    } else if (pending == DELETE_FILE || pending == COPY_FILE) {
        window_row(WINDOW_ACTIONS, pending == DELETE_FILE ? "Удалить? [1 Да] [2 Нет]" :
                   "Перезаписать? [1 Да] [2 Нет]", UI_QUESTION, -1);
        window_row(WINDOW_MESSAGE, info->message, UI_REPLY, -1);
    } else {
        window_row(WINDOW_ACTIONS, "[7 Имя]  [8 Удалить]  [9 Папка]  [0 Пуск]", UI_COMMAND, -1);
        window_row(WINDOW_MESSAGE, info->copying ? "Копирование. АР2 отменяет." :
                   info->message, UI_REPLY, -1);
    }
}


/* Only NET/SHARE. Never truncate the extension, never replace an existing
   file, and never start a writer until the operator accepts the exact name. */
static u16 suggestion(Incoming *r)
{
    const char *s=r->input, *end=s+text_length(s);
    while (end>s && end[-1]!=' ') --end;
    if (end<=s || !*end) return DN_INVALID;
    u32 bytes=0;
    for (const char *n=end;*n;++n) {
        if (*n<'0'||*n>'9'||bytes>429496729UL || (bytes==429496729UL && *n>'5')) return DN_INVALID;
        bytes=bytes*10+(*n-'0');
    }
    while (end>s && end[-1]==' ') --end;
    const char *dot=end;
    for (const char *p=s;p<end;++p) {
        if (*p=='/' || *p==':' || *p=='\\') return DN_INVALID;
        if (*p=='.') dot=p;
    }
    if (end-dot>4 || dot==s || dot+1==end) return DN_NAME_LIMIT;
    char stem[9],ext[5],name[NAME_CAP];
    u8 n=0,l=0;
    for (const char *p=s;p<dot && n<8;++p) {
        u8 c=upper(*p);
        if (!((c>='A'&&c<='Z') || (c>='0'&&c<='9') || (c>=128&&c<=159) || c==240 || c=='_')) {
            if (!n || stem[n-1]=='_') continue;
            c='_';
        }
        stem[n++]=c;
    }
    if (!n) return DN_NAME_LIMIT;
    while (dot<end) ext[l++]=upper(*dot++);
    ext[l]=0;
    for (u16 i=1;i<=4097;i++) {
        u8 j=n;
        memcpy(name,stem,n);
        if (i>1) {
            u16 v=i; u8 d=0; char digits[4];
            do {digits[d++]='0'+v%10; v/=10;} while (v);
            if (j+d>=8) j=7-d;
            name[j++]='_';
            while (d) name[j++]=digits[--d];
        }
        text_copy(name+j,ext,sizeof(ext));
        if (!fs_name(name)) return DN_NAME_LIMIT;
        VolumeRequest item={0};
        u16 status=v2_named(r->parent,name,V2_FIND,&item);
        if (status==DN_MISSING) {
            text_copy(r->out,name,NAME_CAP);
            return DN_OK;
        }
        if (status) return status;
        keyboard_sample();
    }
    return DN_FULL;
}

u16 module_main(u16 op,void *arg)
{
    switch(op) {
    case DESK_LIST:
        memcpy(arg,held,parked*sizeof(Place));
        return DN_OK;
    case DESK_CLEAR:
        parked=parked_argon=chooser=0;
        return DN_OK;
    case DESK_NAME: return suggestion(arg);
    case DESK_SWITCH: return change(arg,0);
    case DESK_POP: return change(arg,1);
    case DESK_MENU: return menu(arg);
    case DESK_LABELS: system_labels(); return DN_OK;
    case DESK_FILES: files_footer(arg); return DN_OK;
    case DESK_CONTAINS: return find((u16)arg)<parked;
    default: return DN_INVALID;
    }
}
