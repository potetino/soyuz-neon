#include "alias.h"
#include "morph.h"
#include "knowledge.h"

#include "meaning_table.h"

static void label_words(Meaning *r)
{
    /* Fact keys and skill names are user data. Never page in morphology
       for these literals, even when they coincide with a program name. */
    u8 kind=r->phrase->count>=2?r->phrase->tags[1]:0;
    u8 literal_query=kind==S_FACT || kind==S_SKILL || kind==S_SYN;
    for (u8 i = 0; i < r->phrase->count; ++i) {
        const char *key = r->phrase->words[i];
        u8 n = text_length(key);
        u8 bucket = crc16(0xffff, key, n) & 127;
        r->role[i] = R_UNKNOWN;
        for (const u8 *p = tokens + start_at[bucket]; *p; p += *p+2)
            if (*p == n && !memcmp(key, p+2, n)) {
                r->role[i] = p[1];
                break;
            }
        if (!r->role[i] && !literal_query && (u8)key[0]>=0xa0) {
            u16 guess=module_call(MOD_MORPH,MORPH_ROLE,(void *)key);
            if (guess>256 && guess<=256+R_DISK) r->role[i]=guess-256;
        }
    }
}

/* Read-only questions and explicitly named built-ins only. No executable
   paths, parameters, MAC addresses or user data are spelling candidates. */
static u16 clarify(const char *message)
{
    ui_role(UI_QUESTION);
    ui_line(message);
    ui_role(UI_REPLY);
    return DN_DONE;
}

static u8 corrected(const char *word)
{
    Match hit = {word,0,0};
    if (know_reserved(word)) return 0;
    u16 type = module_call(MOD_SPELLING,0,&hit);
    if (type < 256 || hit.edits != 1) return 0;
    switch (type - 256) {
    case W_MEM: return R_MEM;
    case W_TIME: return R_TIME;
    case W_TASK: return R_TASK;
    case W_DEV: return R_DEVICE;
    case W_SELF: return R_SELF;
    case W_FIND: return R_FIND;
    default: return 0;
    }
}

/* Recover the exact source bytes. A normalized token is never an I/O argument. */
static u16 find_literal(Correction *r, const char *name)
{
    char saved[NAME_CAP];
    const char *s=r->line;
    while (*s) {
        while (*s==' ' || *s==',') ++s;
        const char *start=s;
        while (*s && *s!=' ' && *s!=',') ++s;
        u16 len=s-start;
        if (!len || len>=NAME_CAP) continue;
        u16 i=0;
        for (; i<len && name[i] && lower(start[i])==(u8)name[i]; ++i)
            saved[i]=start[i];
        if (i==len && !name[i]) {
            saved[i]=0;
            return emit(r->out,"найди файл",saved) ? DN_OK : DN_INVALID;
        }
    }
    return DN_UNHANDLED;
}

static u8 literal(const char *s)
{
    const char *dot = 0;
    for (const char *p = s; *p; ++p)
        if (*p == '.') dot = p;
    if (!dot || dot == s || !dot[1] || text_length(s) >= NAME_CAP)
        return 0;
    char name[NAME_CAP];
    u8 i = 0;
    do { name[i] = upper(s[i]); } while (s[i++]);
    return fs_name(name);
}

static u8 clean(const char *s)
{
    for (; *s; ++s) {
        u8 c = lower(*s);
        if ((c >= 'a' && c <= 'z') || (c >= 0xa0 && c <= 0xaf) ||
            (c >= 0xe0 && c <= 0xef) || c == 0xf1 || (c >= '0' && c <= '9') ||
            c == ' ' || c == ',' || c == '.' || c == '-' || c == '_') continue;
        if ((c != '?' && c != '!') || s[1]) return 0;
    }
    return 1;
}

static const char *app_name(u8 obj)
{
    switch (obj) {
    case R_EDITOR: return "блокнот";
    case R_FILES: return "файловый менеджер";
    case R_CALC: return "калькулятор";
    case R_ARGON: return "аргон";
    case R_A2: return "a2pico";
    case R_SETUP: return "настройки";
    }
    return 0;
}

static u16 resolve(Correction *r)
{
    const Phrase *p = r->phrase;
    Meaning m = {.phrase=p};
    label_words(&m);
    u8 verb=0, obj=0, label=0, active=0, vague=0, file=0, folder=0;
    u8 player=0, text=0, fs=0, work=0, where=0, ask=0, unknown=0;
    const char *name = 0;
    u8 options=0, disk=0, game=0, write=0, some=0;
    for (u8 i=0; i<p->count; ++i) {
        u8 role=m.role[i];
        if (role==R_NO) {
            ui_line("Команда с отрицанием пропущена.");
            return DN_DONE;
        }
        if (role==R_OPTIONS) options=1;
        if (role==R_DISK) disk=1;
        if (p->tags[i]==S_GAME) game=1;
        if (role==R_VAGUE) vague=1;
        if (role==R_PLAYER) player=1;
    }
    if (options) {
        if (player) return clarify("Какой источник звука выбрать? Встроенный или АРГОН?");
        if (disk) return clarify("Какую дискету выбрать? Дискета 0 или Дискета 1?");
        if (m.role[0]==R_RUN || m.role[0]==R_OPEN)
            return clarify("Какую программу открыть? Назовите только одну.");
        return clarify("Что именно показать? Укажите один объект.");
    }
    if (game && p->count>2 && text_equal(p->words[1],"одну"))
        return clarify("Какую игру запустить? Назовите игру.");
    if (vague) {
        if (m.role[0]==R_COPY) return clarify("Какой файл скопировать и куда? Укажите путь.");
        if (player) return clarify("Какой источник звука выбрать? Встроенный или АРГОН?");
        if (m.role[0]==R_RESTORE) return clarify("К какому окну перейти? Укажите название.");
        return clarify("Какую программу или игру открыть? Назовите её.");
    }
    if (!clean(r->line)) return DN_UNHANDLED;
    /* Correct only one unrecognised noun in a request. Do not apply
       fuzzy matching in the window route, to literal paths or verbs. */
    u8 miss=0;
    for (u8 i=0;i<p->count;i++) {
        if (m.role[i]!=R_UNKNOWN) continue;
        if (miss) { miss=0; break; }
        miss=i+1;
    }
    if (miss && !p->tags[miss-1] && !know_reserved(p->words[miss-1])) {
        u16 k=module_call(MOD_SPELLING,REPAIR_OBJECT,(void *)p->words[miss-1]);
        if (k>256) m.role[miss-1]=k-256;
    }
    for (u8 i=0; i<p->count; ++i) {
        u8 role=m.role[i];
        switch (role) {
        case R_REF:
            if (!text_equal(p->words[i],"этого")) return DN_UNHANDLED;
            continue;
        case R_FILL: case R_SYS: case R_YOU: continue;
        case R_ASK: ask=1; continue;
        case R_WRITE: write=1; continue;
        case R_SOME: some=1; continue;
        case R_APP: case R_APPS: label=1; continue;
        case R_RUNNING: case R_CURRENT: active=1; continue;
        case R_TEXT: text=1; continue;
        case R_WORK: work=1; continue;
        case R_FS: fs=1; continue;
        case R_FILE: file=1; continue;
        case R_DIR: case R_CONTENT: folder=1; continue;
        case R_WHERE: where=1; continue;
        case R_SHOW: case R_OPEN: case R_RUN: case R_FIND:
            if (verb && (role != R_SHOW || verb != role))
                return clarify("Уточните действие. Что сделать сначала?");
            verb=role;
            continue;
        case R_COPY:
            if (p->count>2 && text_equal(p->words[p->count-1],"надо"))
                return clarify("Какой файл скопировать и куда? Укажите путь.");
            return DN_UNHANDLED;
        case R_UNKNOWN:
            if (literal(p->words[i])) {
                if (name) return DN_UNHANDLED;
                name=p->words[i];
                continue;
            }
            if (unknown) return DN_UNHANDLED;
            unknown=i+1;
            continue;
        case R_EDITOR: case R_FILES: case R_MANAGER: case R_CALC: case R_SETUP:
        case R_ARGON: case R_A2: case R_TASK: case R_TIME: case R_SELF:
        case R_DEVICE: case R_MEM: case R_DOCS: break;
        default: return DN_UNHANDLED;
        }
        if (role==R_ARGON && obj==R_DEVICE && i && text_equal(p->words[i-1],"плату")) obj=0;
        if (obj && obj!=role) return clarify("Что именно показать? Укажите один объект.");
        obj=role;
    }
    if (unknown) {
        const char *miss=p->words[unknown-1];
        if (name && !verb && file && !where && !obj) {
            if (corrected(miss)!=R_FIND) return DN_UNHANDLED;
            verb=R_FIND;
        } else if (!obj && !name && !file && !label && (ask || verb==R_SHOW)) {
            obj=corrected(miss);
            if (!obj || obj==R_FIND) return DN_UNHANDLED;
        } else return DN_UNHANDLED;
    }
    if ((write || some) && (obj!=R_EDITOR || !write)) return DN_UNHANDLED;
    if ((obj==R_EDITOR || obj==R_FILES || obj==R_CALC || obj==R_SETUP) && ask && !verb &&
        (text_equal(p->words[0],"нужна") || text_equal(p->words[1],"нужен") ||
         text_equal(p->words[0],"хочу") || text_equal(p->words[0],"посмотреть")))
        verb=R_OPEN;
    if (obj==R_MANAGER && fs) obj=R_FILES;
    if ((obj==R_FILES || obj==R_SETUP || obj==R_CALC) && verb==R_SHOW && !active && !label) verb=R_OPEN;
    if (fs && obj!=R_FILES) return DN_UNHANDLED;
    if (text && obj!=R_EDITOR) return DN_UNHANDLED;
    if (work && obj!=R_FILES && obj!=R_EDITOR) return DN_UNHANDLED;
    if (name || file || where) {
        if (name && !obj && !label && !folder && !fs &&
            (verb==R_FIND || (where && (!verb || verb==R_SHOW))))
            return find_literal(r,name);
        return DN_UNHANDLED;
    }
    if (folder && obj!=R_DOCS) return DN_UNHANDLED;
    if (verb==R_FIND) return DN_UNHANDLED;
    if (verb==R_RUN || verb==R_OPEN) {
        const char *app=app_name(obj);
        if (app && !active && emit(r->out,"запусти программу",app)) return DN_OK;
        if (verb!=R_OPEN || obj!=R_DOCS) return DN_UNHANDLED;
    }
    if (active && !obj && (label || ask || verb==R_SHOW)) obj=R_TASK;
    if (label && obj!=R_TASK) return DN_UNHANDLED;
    const char *result;
    switch (obj) {
    case R_MEM: result="память"; break;
    case R_SELF: result="кто ты"; break;
    case R_TIME: result="время"; break;
    case R_DEVICE: result="устройства"; break;
    case R_TASK: result="задачи"; break;
    case R_DOCS: result="покажи мои документы"; break;

    default: return DN_UNHANDLED;
    }
    text_copy(r->out,result,LINE_MAX+1);
    return DN_OK;
}

u16 module_main(u16 op, void *arg)
{
    if (!arg) return DN_OK;
    if (op==WORD_ROLES) { label_words(arg); return DN_OK; }
    return resolve(arg);
}
