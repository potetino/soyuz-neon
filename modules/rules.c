#include "coach.h"
#include "language.h"
#include "tools_ui.h"
#include "v2_file.h"

/* The record contains data, never a shell script. Only PLAN's read-only
   grammar can interpret it. UR6 cannot be passed to a nested module. */
#define LIMIT 4
#define FILE_NAME "ROUTES.DAT"
typedef struct { char name[16],body[LINE_MAX+1]; } Rule;
typedef struct { u16 magic; u8 version,boot; Rule items[LIMIT]; } Table;
static Table draft;
static u16 dir,serial,checksum;

static u16 locate(VolumeRequest *r,u8 writing)
{
    /* A read must not invalidate the CF lookup index. Recheck media on commit. */
    u16 rc=writing?volume_call(V2_MOUNT,r):DN_OK;
    if (!rc) rc=v2_named(0,"AI",V2_FIND,r);
    if (!writing && rc==DN_NO_MEDIA && !volume_call(V2_MOUNT,0)) rc=v2_named(0,"AI",V2_FIND,r);
    if (!rc) rc=v2_named(r->id,"MEMORY",V2_FIND,r);
    if (rc || r->kind!=V2_DIRECTORY) return rc?rc:DN_FORMAT;
    u16 parent=r->id;
    rc=v2_named(parent,FILE_NAME,V2_FIND,r);
    if (rc==DN_MISSING) { r->id=0; rc=DN_OK; }
    r->parent=parent;
    return rc;
}

static u16 load(void)
{
    VolumeRequest r={0};
    u16 rc=locate(&r,0);
    if (rc) return rc;
    dir=r.parent;
    serial=checksum=0;
    if (!r.id) {
        memset(&draft,0,sizeof(draft));
        draft.magic=0x5253;
        draft.version=1;
        return DN_OK;
    }
    if (r.bytes!=sizeof(Table)) return DN_FORMAT;
    Table data;
    serial=r.serial;
    checksum=r.crc;
    rc=v2_small(&r,&data,sizeof(data));
    if (rc) return rc;
    if (data.magic!=0x5253 || data.version!=1 || data.boot>LIMIT ||
        (data.boot && !data.items[data.boot-1].name[0])) return DN_FORMAT;
    for (u8 i=0;i<LIMIT;i++) {
        Rule *a=&data.items[i];
        if (a->name[15] || a->body[LINE_MAX] || !!a->name[0]!=!!a->body[0]) return DN_FORMAT;
        if (!a->name[0]) continue;
        for (u8 j=0;j<i;j++) if (text_equal(a->name,data.items[j].name)) return DN_FORMAT;
    }
    memcpy(&draft,&data,sizeof(data));
    return DN_OK;
}

static u16 save(void)
{
    VolumeRequest r={0};
    u16 rc=locate(&r,1);
    if (rc) return rc;
    if (r.parent!=dir || (r.id ? (!serial || serial!=r.serial || checksum!=r.crc) : serial))
        return DN_STALE;
    Table data;
    memcpy(&data,&draft,sizeof(data));
    rc=v2_store(dir,FILE_NAME,&data,sizeof(data),r.id?V2_REPLACE:0);
    if (!rc) ui_line("Правила сохранены.");
    return rc;
}

static u16 process(const Rule *a,u16 op)
{
    Phrase p;
    char line[LINE_MAX+1];
    text_copy(line,a->body,sizeof(line));
    u16 rc=phrase_parse(line,&p);
    if (!rc) rc=module_call(MOD_PLAN,op,&p);
    return rc==DN_DONE?DN_OK:rc;
}
static const char *skip(const char *s)
{
    while (*s && *s!=' ') ++s;
    while (*s==' ') ++s;
    return s;
}
#define eq(i,w) text_equal(p->words[i],w)
u16 module_main(u16 op,void *arg)
{
    if (op==PLAN_CLOCK) return save();
    u16 rc=load();
    if (rc) return rc;
    if (op==RULE_BOOT) {
        if (!draft.boot) return DN_OK;
        Rule *a=&draft.items[draft.boot-1];
        ui_text("Автозапуск: "); ui_line(a->name);
        return process(a,RULE_RUN);
    }
    PhraseInput *request=arg;
    Phrase *p=request->phrase;
    if ((p->count==1 && eq(0,"правила")) ||
        (p->count==2 && eq(0,"покажи") && eq(1,"правила"))) {
        for (u8 i=0;i<LIMIT;i++) {
            Rule *a=&draft.items[i];
            if (a->name[0]) { ui_text(a->name); ui_text(" > "); ui_line(a->body); }
        }
        ui_text("Автозапуск: "); ui_line(draft.boot?draft.items[draft.boot-1].name:"выключен");
        ui_line("Справка: Объясни правила");
        return DN_OK;
    }
    u8 add=eq(0,"правило"),boot=eq(0,"автозапуск");
    if (add ? p->count<4 : boot ? p->count!=2 :
        (p->count!=3 || !eq(1,"правило") || (!eq(0,"удали") && !eq(0,"выполни"))))
        return DN_INVALID;
    const char *name=p->words[add||boot?1:2];
    if (text_length(name)>15) return DN_INVALID;
    u8 slot=LIMIT,free=LIMIT;
    for (u8 i=0;i<LIMIT;i++) {
        Rule *a=&draft.items[i];
        if (!a->name[0]) free=i;
        else if (text_equal(name,a->name)) slot=i;
    }
    if (text_equal(name,"выключить")) {
        if (!boot) return DN_INVALID;
        draft.boot=0;
        ui_line("Выключить автозапуск?");
    } else if (add) {
        if (slot<LIMIT) return DN_EXISTS;
        if (free==LIMIT) return DN_FULL;
        Rule *a=&draft.items[free];
        text_copy(a->name,name,sizeof(a->name));
        text_copy(a->body,skip(skip(request->line)),sizeof(a->body));
        rc=process(a,RULE_CHECK);
        if (rc) { ui_line("Только запросы сведений. Объясни правила"); return rc; }
        ui_text("Записать правило "); ui_line(name); ui_line(a->body);
    } else {
        if (slot==LIMIT) return DN_MISSING;
        Rule *a=&draft.items[slot];
        if (boot) {
            rc=process(a,RULE_CHECK);
            if (rc) return rc;
            draft.boot=slot+1;
            ui_text("При включении: "); ui_line(a->body);
        } else if (eq(0,"выполни")) return process(a,RULE_RUN);
        else {
            if (draft.boot==slot+1) { draft.boot=0; ui_line("Автозапуск отключится."); }
            ui_text("Удалить правило "); ui_line(name);
            memset(a,0,sizeof(*a));
        }
    }
    ui_line("Введите Да или Нет.");
    return DN_CONFIRM;
}
