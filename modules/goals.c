#include "coach.h"
#include "banks.h"
#include "knowledge.h"
#include "tools_ui.h"
#include "v2_file.h"

/* Persistent profiles contain only enumerated queries. The memo is inert
   even when imported from an external machine. No recursive user programs. */
typedef struct { u8 count, ids[6]; char memo[LINE_MAX+1]; } Revision;
typedef struct { u16 magic; u8 format, undo; Revision current,previous; } Profile;
static Profile draft;
static u16 parent,volume,id,checksum;
static char file[NAME_CAP];
static const char *const title[]={"","","","состояние","память","время","задачи","устройства","диски"};
static const char *const defaults[]={"запуск","копия","связь","сводка","работа"};
/* Each objective needs a set of checks. The order below puts prerequisites
   before dependent checks. Work combines two independently learned goals. */
static const u8 checks[][5]={
    {A_TASKS,A_MEMORY,0},
    {A_DEVICES,A_VOLUMES,A_MEMORY,0},
    {A_DEVICES,A_TIME,0},
    {A_STATUS,A_TASKS,A_MEMORY,A_TIME,0}
};
static u8 valid(const Revision *r)
{
    if (r->count>6 || r->memo[LINE_MAX]) return 0;
    for (u8 i=0;i<r->count;i++) {
        if (r->ids[i]<A_STATUS || r->ids[i]>A_VOLUMES) return 0;
        for (u8 j=0;j<i;j++) if (r->ids[j]==r->ids[i]) return 0;
    }
    for (const char *s=r->memo;*s;s++) if ((u8)*s<32) return 0;
    return 1;
}
static u16 folder(VolumeRequest *r)
{
    /* Keep the live catalog index for reads. Remount before publishing. */
    u16 rc=v2_named(0,"AI",V2_FIND,r);
    if (rc==DN_NO_MEDIA && !volume_call(V2_MOUNT,0)) rc=v2_named(0,"AI",V2_FIND,r);
    if (!rc) rc=v2_named(r->id,"MEMORY",V2_FIND,r);
    if (rc) return rc;
    if (r->kind!=V2_DIRECTORY) return DN_FORMAT;
    return DN_OK;
}
static u16 load(const char *key)
{
    u8 n=text_length(key);
    if (!n || n>8 || text_equal(key,"и")) return DN_INVALID;
    for (u8 i=0;i<n;i++) file[i]=upper(key[i]);
    text_copy(file+n,".G18",NAME_CAP-n);
    if (!fs_name(file)) return DN_INVALID;
    VolumeRequest r={0};
    u16 rc=v2_named(parent,file,V2_FIND,&r);
    memset(&draft,0,sizeof(draft));
    id=checksum=0;
    if (rc==DN_MISSING) {
        draft.magic=0x474e;
        draft.format=1;
        return DN_OK;
    }
    if (rc) return rc;
    if (r.bytes!=sizeof(Profile)) return DN_FORMAT;
    id=r.id;
    checksum=r.crc;
    Profile local;
    rc=v2_small(&r,&local,sizeof(local));
    if (rc) return rc;
    if (local.magic!=0x474e || local.format!=1 || local.undo>1 ||
        !valid(&local.current) || !valid(&local.previous)) return DN_FORMAT;
    memcpy(&draft,&local,sizeof(local));
    return DN_OK;
}
static u16 save(void)
{
    VolumeRequest r={0};
    u16 rc=volume_call(V2_MOUNT,&r);
    if (!rc) rc=folder(&r);
    if (rc) return rc;
    if (r.id!=parent || volume!=r.serial) return DN_STALE;
    rc=v2_named(parent,file,V2_FIND,&r);
    if (rc && rc!=DN_MISSING) return rc;
    if (id ? (rc || r.id!=id || r.crc!=checksum || r.bytes!=sizeof(Profile)) : !rc)
        return DN_STALE;
    Profile local;
    memcpy(&local,&draft,sizeof(local));
    rc=v2_store(parent,file,&local,sizeof(local),id?V2_REPLACE:0);
    if (!rc) {
        plan_size=0;
        ui_line("Карточка сохранена.");
        ui_line("Запросите план заново.");
    }
    return rc;
}
static void show(const Revision *r)
{
    if (!r->count) ui_line("Своих шагов нет.");
    for (u8 i=0;i<r->count;i++) {
        ui_number(i+1); ui_text(". "); ui_line(title[r->ids[i]]);
    }
    if (r->memo[0]) { ui_text("Заметка: "); ui_line(r->memo); }
}
static u8 insert(Revision *r,u8 action)
{
    for (u8 j=0;j<r->count;j++) if (action==r->ids[j]) return 0;
    r->ids[r->count++]=action;
    return 1;
}
static u16 expand(const char *key,Revision *out)
{
    u16 rc=load(key);
    if (rc) return rc;
    Revision *r=&draft.current;
    if (r->count) {
        ui_text("Ваш порядок: "); ui_line(key);
        for (u8 i=0;i<r->count;i++) insert(out,r->ids[i]);
        return DN_OK;
    }
    u8 k=0;
    while (k<5 && !text_equal(key,defaults[k])) k++;
    if (k==5) {
        ui_text("Нужны шаги для цели "); ui_line(key);
        ui_line("Пример: Исправь цель утро на время затем задачи");
        return DN_DONE;
    }
    if (k==4) {
        rc=expand(defaults[0],out);
        return rc?rc:expand(defaults[1],out);
    }
    for (u8 i=0;checks[k][i];i++) insert(out,checks[k][i]);
    return DN_OK;
}
#define eq(i,w) text_equal(p->words[i],w)
static u16 compose(Phrase *p)
{
    Revision result={0};
    if (p->count==5 && eq(1,"запуск") && eq(2,"на") && eq(4,"киб")) {
        u16 need=0;
        const char *digit=p->words[3];
        while (*digit) {
            if (*digit<'0' || *digit>'9' || need>409) return DN_INVALID;
            need=need*10+*digit++-'0';
        }
        if (!need || need>4096) return DN_INVALID;
        u16 free=bank_available()*8;
        ui_text("Свободно "); ui_number(free); ui_line(" КиБ.");
        if (need>free) {
            ui_text("Не хватает "); ui_number(need-free); ui_line(" КиБ.");
            ui_line("Сначала проверьте память и занятые задачи.");
            insert(&result,A_MEMORY);
            insert(&result,A_TASKS);
        } else {
            ui_line("По объему достаточно. Непрерывность не проверена.");
            u16 rc=expand(p->words[1],&result);
            if (rc) return rc;
        }
    } else if (p->count<2 || p->count%2) return DN_INVALID;
    else for (u8 i=1;i<p->count;i+=2) {
        if (i>1 && !eq(i-1,"и")) return DN_INVALID;
        u16 rc=expand(p->words[i],&result);
        if (rc) return rc;
    }
    memcpy(plan_steps,result.ids,result.count);
    plan_size=result.count;
    ui_line("Предлагаю проверить:");
    show(&result);
    ui_line("Выполни план / Сохрани план утро");
    return DN_OK;
}
static u16 list(void)
{
    ui_line("Цель запуск / копия / связь / сводка");
    ui_line("Цель работа = запуск и копия");
    ui_line("Объясни цели / Объясни заметки / Объясни исправления");
    VolumeRequest r={.parent=parent};
    u16 rc;
    while (!(rc=volume_call(V2_NEXT,&r))) {
        u8 n=text_length(r.name);
        if (r.kind!=V2_FILE || n<5 || !text_equal(r.name+n-4,".G18")) continue;
        r.name[n-4]=0;
        ui_text("Карточка: "); ui_line(r.name);
    }
    return rc==DN_MISSING?DN_OK:rc;
}
static const char *tail(const char *s)
{
    while (*s && *s!=' ') s++;
    while (*s==' ') s++;
    return s;
}
u16 module_main(u16 op,void *arg)
{
    if (op==PLAN_CLOCK) return save();
    PhraseInput *req=arg;
    Phrase *p=req->phrase;
    if (eq(0,"цель")) plan_size=0;
    VolumeRequest r={0};
    u16 rc=folder(&r);
    if (rc) return rc;
    parent=r.id; volume=r.serial;
    if (eq(0,"цели")) return p->count==1?list():DN_INVALID;
    if (eq(0,"цель")) return compose(p);
    u8 note=eq(0,"заметка");
    if (p->count<3 || (!note && !eq(0,"исправь") && p->count!=3)) return DN_INVALID;
    const char *name=p->words[note?1:2];
    rc=load(name);
    if (rc) return rc;
    Revision *now=&draft.current;
    if (eq(0,"вспомни")) {
        if (!now->memo[0]) return DN_MISSING;
        ui_line(now->memo);
        return DN_OK;
    }
    if (eq(0,"откати")) {
        if (!draft.undo) return DN_MISSING;
        *now=draft.previous;
        memset(&draft.previous,0,sizeof(Revision));
        draft.undo=0;
        ui_text("Вернуть всю карточку: ");
    } else {
        draft.previous=*now;
        draft.undo=1;
        if (note) {
            const char *text=tail(tail(req->line));
            if (!*text) return DN_INVALID;
            text_copy(now->memo,text,sizeof(now->memo));
        } else if (p->count==5 && eq(3,"по") && (eq(4,"плану") || eq(4,"примеру"))) {
            u8 example=eq(4,"примеру");
            if (example && !suggested) {
                ui_line("Сначала повторите два или три запроса дважды.");
                return DN_DONE;
            }
            u8 length=example?suggested:plan_size;
            if (!length || length>SKILL_STEPS) return DN_MISSING;
            const u8 *steps=example?recent+6-length:plan_steps;
            now->count=0;
            for (u8 i=0;i<length;i++) {
                if (steps[i]<A_STATUS || steps[i]>A_VOLUMES) return DN_INVALID;
                insert(now,steps[i]);
            }
        } else {
            if (p->count<5 || !eq(3,"на") || !(p->count%2)) return DN_INVALID;
            now->count=0;
            for (u8 i=4;i<p->count;i+=2) {
                if (i>4 && !eq(i-1,"затем") && !eq(i-1,"и")) return DN_INVALID;
                u8 a=A_STATUS;
                while (a<=A_VOLUMES && !eq(i,title[a])) a++;
                if (a>A_VOLUMES || !insert(now,a)) return DN_INVALID;
            }
        }
        if (!valid(now)) return DN_INVALID;
        memset(now->ids+now->count,0,sizeof(now->ids)-now->count);
        u8 used=text_length(now->memo);
        memset(now->memo+used,0,sizeof(now->memo)-used);
        if (!memcmp(now,&draft.previous,sizeof(Revision))) return DN_EXISTS;
        ui_text("Записать карточку: ");
    }
    ui_line(name);
    show(now);
    ui_line("Введите Да или Нет.");
    return DN_CONFIRM;
}
