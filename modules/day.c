#include "personal.h"
#include "calendar.h"
#include "alarm.h"
#include "desk.h"
#include "native.h"
#include "panel.h"

typedef struct {u16 date,at;u8 type;char note[53];} Entry;
typedef struct {Entry item[8];} Agenda;
_Static_assert(sizeof(Agenda)<=480,"schedule");
static HomeFile pending;
static Agenda live;
static u16 last_minute,last_date;
static u8 loaded,adding;
static u8 valid(const Entry *e)
{
    return e->type<=3 && (!e->type || (e->date<=36524 && e->at<1440 &&
        field(e->note,sizeof(e->note)) && (e->type==3 || e->note[0])));
}
static u16 now(void)
{
    u16 h=rtc_now>>16;
    u8 m=rtc_now>>8;
    return h*60+m;
}
static void print_time(u16 time)
{
    u8 m=time%60;
    ui_number(time/60);ui_put(':');
    if (m<10) ui_put('0');
    ui_number(m);
}
static void show(Entry *e)
{
    if (e->type==1) {
        u16 d=e->date;u8 y=0,m=1;
        while (d>=365+!(y&3)) {d-=365+!(y&3);y++;}
        while (d>=month_length(m,y)) {d-=month_length(m,y);m++;}
        ui_number(d+1);ui_put('.');ui_number(m);ui_put(' ');
    } else ui_text("Ежедневно ");
    print_time(e->at);ui_text("  ");
    ui_line(e->type==3?"Музыка на АРГОН":e->note);
}
static u16 load(void)
{
    u16 rc=person_load(AGENDA,&pending);
    if (rc) return rc;
    Agenda *a=(void*)pending.data.bytes;
    for (u8 i=0;i<8;i++) if (!valid(a->item+i)) return DN_FORMAT;
    return DN_OK;
}
static void install(void)
{
    memcpy(&live,pending.data.bytes,sizeof(live));
    alarm_state.personal=0;
    for (u8 i=0;i<8;i++) if (live.item[i].type) alarm_state.personal=1;
    loaded=1;
    last_minute=last_date=65535;
}
static u16 tick(void)
{
    if (clock_elapsed || clock_date>36524 || native_tasks || parked || transfer_active || panel.playing) return DN_OK;
    /* A streaming game can evict the idle overlay on 2 MiB. */
    if (!loaded) {
        u16 rc=load();
        if (rc) return rc;
        install();
    }
    u16 t=now(),date=clock_date;
    if (t==last_minute && date==last_date) return DN_OK;
    last_minute=t;last_date=date;
    for (u8 i=0;i<8;i++) {
        Entry *e=live.item+i;
        if (!e->type) continue;
        /* The persisted date is the first occurrence still outstanding.
           Coalesce missed days, keeping today's occurrence if still ahead. */
        if (e->date>date || (e->date==date && e->at>t)) continue;
        u8 late=e->date!=date || e->at!=t;
        Entry due=*e;
        u16 rc=load();
        if (!rc && memcmp(pending.data.bytes,&live,sizeof(live))) rc=DN_STALE;
        if (!rc) {
            Entry *f=((Agenda*)pending.data.bytes)->item+i;
            if (due.type==1 || (date==36524 && t>=due.at)) memset(f,0,sizeof(*f));
            else f->date=date+(t>=due.at);
            rc=person_save(&pending);
        }
        if (rc) {ui_line("Не удалось обновить напоминание."); return DN_OK;}
        install();
        if (late) {
            ui_text("Пропущено в ");print_time(due.at);ui_line(".");
        }
        if (due.type==3) {
            if (late) {
                ui_line("Музыка не запущена. Для запуска откройте АРГОН.");
                return DN_DONE;
            }
            if (t!=now() || date!=clock_date || module_call(MOD_ROUTINE,PERSON_PLAY,0))
                ui_line("Музыка по расписанию не запущена.");
            module_drop(MOD_ROUTINE);
            return DN_OK;
        }
        ui_text("Напоминание: ");ui_line(due.note);
        return DN_DONE;
    }
    return DN_OK;
}
static const char *skip(const char *s)
{
    while (*s==' ') s++;
    return s;
}
static const char *parse_time(const char *s,u16 *out)
{
    u16 h=0,m=0;
    if (*s<'0' || *s>'9') return 0;
    h=*s++-'0';
    if (*s>='0' && *s<='9') h=h*10+*s++-'0';
    if (*s==':') {
        s++;
        if (*s<'0'||*s>'5'||s[1]<'0'||s[1]>'9') return 0;
        m=10*(*s-'0')+s[1]-'0';
        s+=2;
    }
    if (h>23 || *s!=' ') return 0;
    s=skip(s);
    const char *tail=tool_arg(s,"утра");
    if (!tail) tail=tool_arg(s,"вечера");
    if (tail) {
        if (!h || h>12) return 0;
        h=h%12+(tool_arg(s,"вечера")?12:0);
        s=tail;
    }
    *out=h*60+m;
    return s;
}
u16 module_main(u16 op,void *arg)
{
    if (op==PERSON_TICK) return tick();
    if (op==PLAN_CLOCK) {
        if (adding) {
            const Entry *e=((Agenda*)pending.data.bytes)->item+adding-1;
            if (clock_elapsed || e->date<clock_date || (e->date==clock_date && e->at<=now())) {
                ui_line("Время прошло. Укажите новую дату и время.");
                return DN_OK;
            }
        }
        u16 rc=person_save(&pending);
        if (!rc) {install();ui_line("Расписание сохранено.");}
        return rc;
    }
    u16 rc=load();
    if (rc) return rc;
    if (op==PERSON_BOOT) {install();return DN_OK;}
    Agenda *a=(void*)pending.data.bytes;
    adding=0;
    const char *s=((PhraseInput*)arg)->line;
    if (tool_word(s,"напоминания") || tool_word(s,"покажи напоминания")) {
        u8 found=0;
        for (u8 i=0;i<8;i++) if (a->item[i].type) {
            ui_number(i+1);ui_text(". ");show(a->item+i);found++;
        }
        if (!found) ui_line("Напоминаний нет.");
        if (clock_elapsed || clock_date>36524) ui_line("Установите дату и время.");
        return DN_OK;
    }
    const char *cancel=tool_arg(s,"отмени напоминание");
    if (cancel) {
        u16 n=decimal(cancel);
        if (!n || n>8 || !a->item[n-1].type) return DN_MISSING;
        ui_text("Отменить: ");show(a->item+n-1);
        memset(a->item+n-1,0,sizeof(Entry));
        return question();
    }
    if (clock_date>36524 || clock_elapsed) {
        ui_line("Установите дату и время в настройках.");return DN_OK;
    }
    const char *when=tool_arg(s,"каждый день в");
    u8 daily=!!when,tomorrow=0;
    if (!when) {when=tool_arg(s,"напомни завтра в");tomorrow=!!when;}
    u16 date=clock_date;
    const char *absolute=tool_arg(s,"напомни на дату");
    if (absolute) {
        date=iso_day(absolute);
        if (date>36524 || absolute[10]!=' ') return DN_INVALID;
        when=tool_arg(skip(absolute+10),"в");
        if (!when) return DN_INVALID;
    }
    u8 reverse=0;
    if (!when) {when=tool_arg(s,"завтра в");if (when) reverse=tomorrow=1;}
    if (!when) when=tool_arg(s,"напомни сегодня в");
    if (!when) when=tool_arg(s,"напомни в");
    u16 at;
    const char *text=when?parse_time(when,&at):0;
    if (reverse && text) text=tool_arg(text,"напомни");
    if (!text || !*text || text_length(text)>52) {
        ui_line("Пример: Напомни завтра в 18:00 позвонить маме");return DN_OK;
    }
    date+=tomorrow;
    if (date<clock_date || (date==clock_date && at<=now())) {
        if (daily) {tomorrow=1;date++;}
        else {ui_line("Выберите будущее время или укажите завтра.");return DN_OK;}
    }
    if (date>36524) return DN_INVALID;
    u8 music=daily && (tool_word(text,"включай музыку") || tool_word(text,"включи музыку"));
    Entry *e=0;
    for (u8 i=0;i<8;i++) {
        Entry *x=a->item+i;
        if (!x->type) {if (!e) e=x;continue;}
        if (x->at==at && (daily || x->type!=1 || x->date==date)) return DN_EXISTS;
    }
    if (!e) return DN_FULL;
    e->type=music?3:daily?2:1;
    e->at=at;e->date=date;
    if (!music) text_copy(e->note,text,sizeof(e->note));
    adding=(e-a->item)+1;
    ui_text("Добавить: ");show(e);
    static const char *const names[]={"суббота","воскресенье","понедельник",
                                     "вторник","среда","четверг","пятница"};
    char iso[]="2000-01-01";
    date_on(iso,date);
    ui_text(iso);ui_text("  ");ui_line(names[date%7]);
    if (daily) {ui_text("Первый запуск: ");ui_line(tomorrow?"завтра":"сегодня");}
    if (music) ui_line("Только в свободном диалоге. Нужна плата АРГОН.");
    return question();
}
