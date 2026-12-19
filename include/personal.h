#ifndef SN_PERSONAL_H
#define SN_PERSONAL_H
#include "coach.h"
#include "language.h"
#include "tools_ui.h"
#include "system_tools.h"
enum { PERSON_MATCH=32, PERSON_SELECT, PERSON_READ, PERSON_SAVE, PERSON_BOOT, PERSON_TICK, PERSON_PLAY, PERSON_ROUTE, SEM_BEGIN, SEM_ASK, SEM_REPLY, SEM_TIME, SEM_HOME };
u16 semantic_turn(void *request,u16 route);
enum { SHOP=1, CASH, PHONE, AGENDA, PREFS, TODO, WORKTIME, VERBS, PERSON_LAST };
typedef struct {
    u16 magic,version,kind;
    u8 bytes[480];
} HomeData;
typedef struct {
    HomeData data;
    u16 parent,serial,id,crc;
} HomeFile;
/* The argument of a nested module must stay outside the UR6 window. */
static inline u16 person_load(u8 type,HomeFile *out)
{
    HomeFile local;
    local.data.kind=type;
    u16 rc=module_call(MOD_ASSIST,PERSON_READ,&local);
    if (!rc) memcpy(out,&local,sizeof(local));
    return rc;
}
static inline u16 person_save(HomeFile *in)
{
    HomeFile local;
    memcpy(&local,in,sizeof(local));
    return module_call(MOD_ASSIST,PERSON_SAVE,&local);
}
static inline u8 same(const char *a,const char *b)
{
    while (*a && lower(*a)==lower(*b)) {a++;b++;}
    return !*a && !*b;
}
static inline u8 field(const char *s,u8 max)
{
    for (u8 i=0;i<max;i++) {
        if (!s[i]) return 1;
        if ((u8)s[i]<32) break;
    }
    return 0;
}
static inline u16 question(void)
{
    ui_line("Введите Да или Нет.");
    return DN_CONFIRM;
}
static inline u16 decimal(const char *s)
{
    u16 x=0;
    while (*s) {
        if (*s<'0'||*s>'9'||x>6553||(x==6553 && *s>'5')) return 0;
        x=x*10+*s++-'0';
    }
    return x;
}
static inline u16 need_date(void)
{
    ui_line("Сначала задайте дату в настройках. Пример: Дата 2026-12-14");
    return DN_DONE;
}
#define IS(i,w) text_equal(p->words[i],w)
#endif
