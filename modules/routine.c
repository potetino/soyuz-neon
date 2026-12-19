#include "personal.h"
#include "dialogue.h"
#include "desk.h"
#include "native.h"
#include "panel.h"
#include "v2_file.h"

typedef struct {char song[NAME_CAP];u8 count,apps[3];} Preferences;
static HomeFile draft;
static u8 job;
static const u8 apps[]={MOD_TEXT_WINDOW,MOD_FILES,MOD_CALC};
static const char *const labels[]={"редактор","проводник","калькулятор"};
static Preferences *prefs(void) {return (void*)draft.data.bytes;}
static u16 read_prefs(void)
{
    u16 rc=person_load(PREFS,&draft);
    if (rc) return rc;
    Preferences *p=prefs();
    if (!field(p->song,NAME_CAP) || (*p->song && !fs_name(p->song)) || p->count>3) return DN_FORMAT;
    for (u8 i=0;i<p->count;i++) if (p->apps[i]>=3) return DN_FORMAT;
    if (!p->count) { p->count=2; p->apps[0]=1; p->apps[1]=0; }
    return DN_OK;
}
static u16 song(void)
{
    if (!*prefs()->song) return DN_OK;
    const char *ext=prefs()->song;
    while (*ext && *ext!='.') ext++;
    if (!same(ext,".MID") && !same(ext,".MOD") && !same(ext,".XM") && !same(ext,".IT") &&
        !same(ext,".STM") && !same(ext,".S3M") && !same(ext,".PSG")) return DN_FORMAT;
    VolumeRequest r={0};
    u16 rc=v2_named(0,"USER",V2_FIND,&r);
    if (!rc) rc=v2_named(r.id,"MUSIC",V2_FIND,&r);
    if (!rc) rc=v2_named(r.id,prefs()->song,V2_FIND,&r);
    if (rc) return rc;
    return r.kind==V2_FILE?DN_OK:DN_FORMAT;
}
static u16 launch(u8 id)
{
    WindowStart w={.module=id,.mode=WIN_LANGUAGE};
    u16 rc=window_request(WIN_START,&w);
    if (!rc && (window_active!=WIN_LANGUAGE || window_app!=id)) return DN_BUSY;
    return rc;
}
static u16 play(void)
{
    if (!system_sound || window_active || parked_argon || panel.playing) return DN_BUSY;
    u16 rc=song();
    if (!rc) rc=launch(MOD_ARGON);
    if (rc) return rc;
    char line[32];
    text_copy(line,"играй всю музыку",sizeof(line));
    if (prefs()->song[0]) text_copy(line+6,prefs()->song,NAME_CAP);
    return window_request(WIN_LINE,line);
}
static void show(void)
{
    Preferences *p=prefs();
    ui_text("Рабочее место: ");
    for (u8 i=0;i<p->count;i++) {ui_text(labels[p->apps[i]]);ui_put(' ');}
    ui_put('\n');
    ui_text("АРГОН: ");ui_line(*p->song?p->song:"вся музыка");
}
u16 module_main(u16 op,void *arg)
{
    if (op==PERSON_PLAY) {
        u16 rc=read_prefs();
        return rc?rc:play();
    }
    Preferences *pref=prefs();
    if (op==PLAN_CLOCK) {
        if (job==1) return play();
        if (job==2) {
            if (window_active || parked || native_tasks || (ram_banks<256 && pref->count>1)) return DN_BUSY;
            for (u8 i=0;i<pref->count;i++) {
                u16 rc=launch(apps[pref->apps[i]]);
                if (rc) return rc;
            }
            return DN_OK;
        }
        u16 rc=person_save(&draft);
        if (!rc) ui_line("Настройки помощника сохранены.");
        return rc;
    }
    job=0;
    PhraseInput *req=arg; Phrase *p=req->phrase;
    const char *s=req->line;
    u16 rc=read_prefs();
    if (rc) return rc;
    if (tool_word(s,"рабочее место")||tool_word(s,"любимая музыка")) {show();return DN_OK;}
    if (tool_word(s,"включи мою любимую музыку") || tool_word(s,"включи любимую музыку")) {
        if (!*pref->song) {ui_line("Сначала укажите файл: Любимая музыка CREEP.MID");return DN_OK;}
        if ((rc=song())) return rc;
        job=1;ui_text("Открыть АРГОН и играть ");ui_line(pref->song);
    } else if (tool_word(s,"подготовь компьютер к работе") || tool_word(s,"подготовь к работе") ||
               tool_word(s,"продолжим вчерашнюю работу") || tool_word(s,"продолжим работу")) {
        job=2;show();ui_line("Открыть программы без восстановления документов?");
    } else if (IS(0,"рабочее") && IS(1,"место")) {
        pref->count=0;
        for (u8 i=2;i<p->count;i++) {
            if (i>2 && IS(i,"и") && i+1<p->count) i++;
            u8 a=0;
            while (a<3 && !IS(i,labels[a])) a++;
            if (a==3 || pref->count==3) return DN_INVALID;
            for (u8 j=0;j<pref->count;j++) if (pref->apps[j]==a) return DN_INVALID;
            pref->apps[pref->count++]=a;
        }
        if (!pref->count) return DN_INVALID;
        show();
    } else {
        const char *name=tool_arg(s,"любимая музыка");
        if (!name) name=tool_arg(s,"запомни любимую музыку");
        if (!name) return DN_INVALID;
        if (tool_word(name,"вся")) pref->song[0]=0;
        else {
            const char *end=tool_name(name,pref->song);
            if (!end || *end) return DN_INVALID;
            if ((rc=song())) return rc;
        }
        show();
    }
    return question();
}
