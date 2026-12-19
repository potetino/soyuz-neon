#include "meaning.h"
#include "app_registry.h"
#include "tools_ui.h"
#include "abi.h"
#include "system_tools.h"
#include "native.h"

static u16 notice(const char *message)
{
    if (window_active == WIN_BACKGROUND)
        ui_line(message);
    else
        window_row(WINDOW_MESSAGE, message, UI_QUESTION, -1);
    return DN_DONE;
}

static u16 preview(const VolumeRequest *selected)
{
    VolumeRequest r = {.id = selected->id};
    u8 device = selected->device;
    u16 status = volume_on(device,V2_GET,&r);
    if (status || r.serial != selected->serial || r.kind != V2_FILE ||
        r.parent != selected->parent || r.bytes != selected->bytes ||
        !text_equal(r.name,selected->name) || r.crc != selected->crc)
        return DN_STALE;
    const char *ext = r.name;
    while (*ext && *ext != '.') ++ext;
    if (!text_equal(ext,".TXT") && !text_equal(ext,".C") && !text_equal(ext,".H")) {
        notice("Нужен текстовый файл TXT, C или H. К файлу 1 — папка.");
        return DN_OK;
    }
    if (r.bytes>512) {
        notice("Для текста свыше 512 Б откройте папку. К файлу и номер.");
        return DN_OK;
    }
    Block block;
    r.offset = 0;
    r.count = (u16)r.bytes;
    r.buffer = &block;
    if (r.count) {
        status = volume_on(device,V2_READ,&r);
        if (status) return status;
        if (r.serial!=selected->serial || r.count!=selected->bytes) return DN_STALE;
    }
    if (crc16(CRC_START,&block,r.count)!=selected->crc) return DN_CRC;
    window_row(2,r.name,UI_QUESTION,-1);
    u16 i = 0;
    for (u8 row=3; row<=22; ++row) {
        char line[WINDOW_INSIDE+1];
        u8 n=0;
        while (i<r.count && n<WINDOW_INSIDE) {
            u8 c=block.bytes[i++];
            if (c=='\r') continue;
            if (c=='\n') break;
            line[n++]= c<32 ? ' ' : c;
        }
        line[n]=0;
        window_row(row,line,UI_REPLY,-1);
    }
    window_row(23,i<r.count ? "Показано начало текста" : "Просмотр без изменений",UI_REPLY,-1);
    window_row(24,"Список   Вернуться к результатам поиска",UI_COMMAND,-1);
    return DN_OK;
}

static u8 target(u8 role)
{
    switch (role) {
    case R_EDITOR: return MOD_TEXT_WINDOW;
    case R_CALC: return MOD_CALC;
    case R_FILES: return MOD_FILES;
    case R_ARGON: return MOD_ARGON;
    case R_A2: return MOD_A2PICO;
    case R_SETUP: return MOD_SYSTEM;
    default: return 255;
    }
}

static u16 tasks(void)
{
    window_request(WIN_MENU,0);
    return DN_DONE;
}

static u16 interpret(Rewrite *r)
{
    Phrase p;
    if (phrase_parse(r->input,&p) || !p.count) return DN_UNHANDLED;
    Meaning m={.phrase=&p};
    u16 err=module_call(MOD_RESOLVE,WORD_ROLES,&m);
    if (ram_banks<256) module_drop(MOD_RESOLVE);
    if (err) return err;
    u8 verb=0, app=255, files=0, manager=0, text=0, active=0, list=0;
    u8 content=0, reference=0, number=0, label=0, other=0, explicit=0;
    u8 document=0;
    for (u8 i=0;i<p.count;++i)
        if (m.role[i]==R_NO || p.tags[i]==S_NEGATE)
            return notice("Команда с отрицанием пропущена.");
    for (u8 i=0;i<p.count;++i) {
        u8 role=m.role[i];
        u8 module=target(role);
        if (module!=255) {
            if (app!=255 && app!=module) return notice("Какое окно вы имеете в виду?");
            app=module;
            continue;
        }
        switch (role) {
        case R_OPTIONS: return notice("Какой из вариантов выбрать? Назовите один.");
        case R_FILL: case R_SYS: break;
        case R_HIDE: case R_RESTORE: case R_CLOSE: case R_READ: case R_OPEN: case R_SHOW:
            if (role==R_READ && verb==R_OPEN && text_equal(p.words[i],"чтения")) break;
            if (verb && verb!=role) return notice("Уточните действие с окном.");
            verb=role; break;
        case R_ASK: explicit=1; break;
        case R_RUNNING: active=1; break;
        case R_TASK: list=1; break;
        case R_APPS: label=1; break;
        case R_WINDOW: case R_APP: case R_WORK: case R_CURRENT: break;
        case R_TEXT: text=1; break;
        case R_FS: files=1; break;
        case R_MANAGER: manager=1; break;
        case R_CONTENT: content=1; break;
        case R_FILE: case R_INDEX:
            document=1;
            reference=1; break;
        case R_REF: reference=1; break;
        default: {
            u8 tag=p.tags[i];
            u8 item=role>=R_FIRST && role<=R_THIRD ? role-R_FIRST+1 :
                tag>=S_ORD1 && tag<=S_ORD8 ? tag-S_ORD1+1 : 0;
            if (!item) other=1;
            else if (number && item!=number) return notice("Какой номер из списка выбрать?");
            else number=item;
        }
        }
    }
    if (files && manager && app==255) app=MOD_FILES;
    else if (manager || files) other=1;
    if (!other && !number && !list && !document && !content && !explicit && !active &&
        app!=255 && (verb==R_RESTORE || verb==R_OPEN) &&
        (!text || app==MOD_TEXT_WINDOW) && app!=window_app) {
        u16 s;
        if (verb==R_RESTORE) s=window_request(WIN_PICK,(void *)(u16)app);
        else {
            WindowStart w={.module=app,.mode=WIN_LANGUAGE,.utility=app==MOD_SYSTEM?UTIL_SETTINGS:0};
            s=window_request(WIN_START,&w);
        }
        return s?notice("Уточните название окна. Покажи задачи."):DN_DONE;
    }
    if (!other && (verb==R_HIDE || verb==R_CLOSE || verb==R_RESTORE)) {
        if (number || list || label || document || content || active ||
            (verb==R_CLOSE && explicit) || (text && app!=MOD_TEXT_WINDOW) ||
            (app!=255 && app!=window_app) || (app==MOD_SYSTEM && window_utility!=UTIL_SETTINGS))
            return notice("Уточните название текущего окна.");
        if (window_active==WIN_BACKGROUND && verb==R_CLOSE && app==255)
            return notice("Окно свёрнуто. Назовите программу для закрытия.");
        text_copy(r->output,verb==R_HIDE ? "покажи диалог" :
                  verb==R_CLOSE ? "закрой программу" : "покажи окно",LINE_MAX+1);
        return DN_OK;
    }
    if (!other && app==255 && !number && (!verb || verb==R_SHOW)) {
        if (list || (active && (label || explicit))) return tasks();
    }
    if (window_app==MOD_SEARCH && window_active==WIN_LANGUAGE && app==255 &&
        (verb==R_READ || verb==R_OPEN || verb==R_SHOW || content || text || (explicit && reference))) {
        if (!other && !list && !active && !label &&
            (reference || number || content || text || verb==R_READ)) {
            char item[2] = {'0'+number,0};
            text_copy(r->output,"прочти строку ",LINE_MAX+1);
            text_copy(r->output+text_length(r->output),item,2);
            return DN_OK;
        }
    }
    if (verb==R_CLOSE || verb==R_RESTORE || verb==R_HIDE)
        return notice("Какое окно? Укажите имя или скажите «Покажи окно».");
    return DN_UNHANDLED;
}

static u8 plain(u8 c)
{
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
           (c >= 0xa0 && c <= 0xaf) || (c >= 0xe0 && c <= 0xef);
}

static const char *next_word(const char *s, char *out)
{
    u8 n = 0;
    while (*s && *s != ' ') {
        u8 c = lower(*s++);
        if (!plain(c) || n == WORD_CAP-1) return 0;
        out[n++] = c;
    }
    out[n] = 0;
    while (*s == ' ') ++s;
    return n ? s : 0;
}

/* A fully qualified file request belongs to LAYOUT_LINE. Leave name
   validation, destination lookup and conflict checks to the DNFS handler. */
static u8 absolute_request(const char *line)
{
    static const char verbs[] =
        "открой\0покажи\0редактируй файл\0создай файл\0создай каталог\0"
        "open\0show\0edit file\0create file\0mkdir\0";
    for (const char *p=verbs; *p; p+=text_length(p)+1) {
        const char *path=tool_arg(line,p);
        if (path && *path=='/') {
            for (; *path; ++path)
                if (*path==' ' || *path==',') return 0;
            return 1;
        }
    }
    return 0;
}

static u16 window_hint(const char *line)
{
    char first[WORD_CAP];
    const char *tail = next_word(line, first);
    if (tail) {
        u8 tag = lex_tag(first);
        const char *find=tool_arg(line,"найди");
        if (!find) find=tool_arg(line,"find");
        if (find && *find) {
            const char *item=tool_arg(find,"файл");
            if (!item) item=tool_arg(find,"file");
            if (item) find=item;
            char name[NAME_CAP];
            if (find[0]=='*' && find[1]=='.') {
                if (text_length(find)<NAME_CAP) {
                    text_copy(name,find,NAME_CAP);
                    name[0]='X';
                    for (u8 i=1;name[i];++i) name[i]=upper(name[i]);
                    if (fs_name(name)) return DN_UNHANDLED;
                }
            } else {
                const char *end=tool_name(find,name);
                if (end && !*end) return DN_UNHANDLED;
            }
        }
        const char *app=tool_arg(line,"запусти программу");
        if (app && *app) {
            char name[LINE_MAX+1];
            Rewrite match={app,name};
            RegistryLaunch entry={.name=app};
            if (!module_call(MOD_UNDERSTAND,RESOLVE_APP,&match) ||
                !module_call(MOD_REGISTRY,REG_FIND,&entry)) return DN_UNHANDLED;
        }
        if ((!*tail && ((tag && tag <= A_VOLUMES) || (!tag && know_reserved(first)))) ||
            tag == A_KNOW || tag == A_LEARN ||
            absolute_request(line) || tool_word(line,"выведи программы") ||
            tool_word(line,"покажи программы") || tool_word(line,"покажи мои документы") ||
            tool_word(line,"покажи память") || tool_word(line,"покажи время") ||
            tool_word(line,"скажи время") || tool_word(line,"кто ты") ||
            tool_word(line,"сколько памяти") || tool_word(line,"что подключено"))
            return DN_UNHANDLED;
    }
    const char *hint;
    switch (window_app) {
    case MOD_ARGON: hint = "Попробуйте: Список | Играй 1 | Стоп | Справка"; break;
    case MOD_FILES: hint = "Попробуйте: Найди *.TXT | Открой USER | Справка"; break;
    case MOD_A2PICO: hint = "Попробуйте: Дискеты | Загрузи диск | Справка"; break;
    case MOD_CALC: hint = "Попробуйте: Посчитай 15 + 27 | Справка"; break;
    case MOD_TEXT_WINDOW: hint = "Попробуйте: Вставь Привет | Сохрани как A.TXT | Справка"; break;
    default: hint = "Не понял. Справка | Покажи диалог | Закрой программу"; break;
    }
    window_row(WINDOW_MESSAGE, hint, UI_QUESTION, -1);
    return DN_DONE;
}

u16 module_main(u16 op,void *arg)
{
    if (op==WINDOW_HINT) return window_hint(arg);
    if (op==READ_RESULT) return preview(arg);
    return interpret(arg);
}
