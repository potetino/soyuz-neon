#include "semantic_frame.h"
#include "calendar.h"

/* Date, time and the reminder predicate may precede or follow the literal.
   Each token belongs to at most one slot. Ambiguity never defaults to a time. */
static char buf[LINE_MAX+1];
static char *w[24];
static u8 used[24],count;
static u8 is(u8 i,const char *s){return i<count && same(w[i],s);}
static u8 hour(const char *word)
{
    static const char *const words[]={"ноль","час","два","три","четыре","пять","шесть","семь",
        "восемь","девять","десять","одиннадцать","двенадцать"};
    for (u8 j=0;j<=12;j++) if (same(word,words[j])) return j;
    if (same(word,"один")) return 1;
    return 255;
}
static u8 weekday(u8 i)
{
    /* 2000-01-01 was a Saturday. */
    static const char *const names[]={"субботу","воскресенье","понедельник",
        "вторник","среду","четверг","пятницу"};
    if (!i || !(is(i-1,"в") || is(i-1,"во"))) return 7;
    for (u8 k=0;k<7;k++) if (is(i,names[k])) return k;
    return 7;
}
static u8 count_days(const char *s)
{
    u16 n=decimal(s);
    if (!n) {
        n=hour(s);
        if (same(s,"одни")) n=1;
    }
    return n<=99?n:0;
}
static u16 parse(Frame *f)
{
    u8 reply=f->missing==ASK_CLOCK,shift=f->intent==SHIFT;
    u8 half=0,verb=0,hasTime=0;
    u16 value=NO_TIME, today=clock_date;
    u8 time_end=255;
    for (u8 i=0;i<count;i++) {
        u8 wd=weekday(i);
        if (is(i,"или")||is(i,"либо")||is(i,"не")) return DN_INVALID;
        if (is(i,"напомни")) {
            if (reply || shift || verb) return DN_INVALID;
            used[i]=1;verb=1;
            if (is(i+1,"мне")) used[++i]=1;
        } else if (is(i,"завтра") || is(i,"сегодня") || is(i,"послезавтра") ||
                   is(i,"через") || wd<7 || (is(i,"на") && is(i+1,"дату"))) {
            if (shift || reply || f->day || today>36524) return DN_INVALID;
            u16 date=today;
            if (is(i,"через")) {
                if (i+2>=count || !(is(i+2,"день") || is(i+2,"дня") || is(i+2,"дней") ||
                    is(i+2,"суток") || is(i+2,"сутки"))) return DN_INVALID;
                u8 days=count_days(w[i+1]);
                if (!days) return DN_INVALID;
                date+=days;
                used[i]=used[i+1]=1;i+=2;
            } else if (wd<7) {
                used[i-1]=1;
                date+=(wd+7-today%7)%7;
            } else if (is(i,"на")) {
                if (i+2>=count) return DN_INVALID;
                date=iso_day(w[i+2]);
                used[i]=used[i+1]=1;i+=2;
            } else if (is(i,"завтра")) date++;
            else if (is(i,"послезавтра")) date+=2;
            if (date>36524) return DN_INVALID;
            used[i]=1;f->day=date+1;
        } else if (phrase_matches(w[i],"вчера\0неделю\0недели\0месяц\0следующий\0следующую\0"
                  "января\0февраля\0марта\0апреля\0мая\0июня\0июля\0августа\0сентября\0октября\0ноября\0декабря\0",0))
            return DN_INVALID;
        else if (is(i,"после") && is(i+1,"работы")) {
            if (hasTime || reply || shift) return DN_INVALID;
            value=WORK_TIME;used[i]=used[i+1]=1;i++;hasTime=1;
        } else if (is(i,"утра") || is(i,"вечера") || is(i,"утром") || is(i,"вечером") || is(i,"дня")) {
            /* "режим дня" is a literal. "через два дня" was consumed above. */
            if (time_end!=i && is(i,"дня")) continue;
            if (half || (time_end!=i && !((is(i,"утром") || is(i,"вечером")) &&
                (is(i+1,"в") || is(i+1,"во"))))) return DN_INVALID;
            half=(is(i,"утра")||is(i,"утром"))?1:2;
            used[i]=1;
        } else if (is(i,"полдень") || is(i,"полночь")) {
            if (hasTime) return DN_INVALID;
            if (i && is(i-1,"в")) used[i-1]=1;
            used[i]=1;value=is(i,"полдень")?720:0;hasTime=1;
        } else {
            const char *p=w[i];
            u8 at=i && (is(i-1,"в")||is(i-1,"во"));
            u8 h=0,m=0;
            if (*p>='0' && *p<='9') {
                h=*p++-'0';
                if (*p>='0' && *p<='9') h=h*10+*p++-'0';
                if (*p=='.' || *p=='/' || *p=='-') return DN_INVALID;
                if (!at && !reply && !shift && *p!=':') continue;
                if (*p==':') {
                    p++;
                    if (*p<'0'||*p>'5'||p[1]<'0'||p[1]>'9') return DN_INVALID;
                    m=10*(p[0]-'0')+p[1]-'0';p+=2;
                }
                if (*p || h>23) return DN_INVALID;
            } else {
                if (!at && !reply && !shift) continue;
                h=hour(p);
                if (h==255) continue;
            }
            if (hasTime && at && (is(i+1,"школу") || is(i+1,"класс") || is(i+1,"кабинет"))) continue;
            if (hasTime) return DN_INVALID;
            if (at) used[i-1]=1;
            used[i]=1;hasTime=1;
            if (is(i+1,"часов")||is(i+1,"часа")) used[++i]=1;
            time_end=i+1;
            value=h*60+m;
        }
    }
    if (!verb && !reply && !shift) return DN_UNHANDLED;
    if (half) {
        if (value>=780 || value<60) return DN_INVALID;
        value=value%720+(half==2?720:0);
    }
    if (shift || reply) {
        for (u8 i=0;i<count;i++) if (!used[i]) return DN_INVALID;
        if (value>=1440) return DN_INVALID;
    } else {
        u8 n=0;
        for (u8 i=0;i<count;i++) if (!used[i]) {
            u8 len=text_length(w[i]);
            if (n+len+(n!=0)>52) return DN_TEXT_LIMIT;
            if (n) f->text[n++]=' ';
            memcpy(f->text+n,w[i],len);n+=len;
        }
        f->text[n]=0;
    }
    if (!shift && !reply) {
        if (today>36524 || clock_elapsed) return need_date();
        if (!f->day) f->day=today+1;
    }
    f->at=value;
    return DN_OK;
}
u16 module_main(u16 op,void *arg)
{
    (void)op;
    Parse *q=arg;
    Frame *f=q->frame;
    const char *s=q->line;
    if (f->missing!=ASK_CLOCK) {
        const char *time=phrase_matches(s,"я заканчиваю работу\0запомни конец работы\0запомни что я заканчиваю работу\0",1);
        f->intent=time?SHIFT:REMIND;
        if (time) s=time;
    }
    text_copy(buf,s,sizeof(buf));
    u8 n=text_length(buf);
    if (n && buf[n-1]=='?') buf[--n]=0;
    count=0;
    memset(used,0,sizeof(used));
    char *p=buf;
    while (*p) {
        while (*p==' ' || *p==',') p++;
        if (!*p) break;
        if (count==24) return DN_TEXT_LIMIT;
        w[count++]=p;
        while (*p && *p!=' ' && *p!=',') p++;
        if (*p) *p++=0;
    }
    return parse(f);
}
