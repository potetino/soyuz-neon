#ifndef DN_CALENDAR_H
#define DN_CALENDAR_H
#include "system_tools.h"
#include "core.h"

/* Day 0 is 2000-01-01, last supported date is 2099-12-31. */
static inline void two(char *where, u8 n)
{
    where[0] = '0' + n / 10;
    where[1] = '0' + n % 10;
}

static inline u8 month_length(u8 month, u8 year)
{
    static const u8 days[] = {31,28,31,30,31,30,31,31,30,31,30,31};
    return days[month - 1] + (month == 2 && !(year & 3));
}

static inline void date_on(char *where, u16 day)
{
    if (day > 36524)
        return;
    u8 year = 0, month = 1;
    while (day >= 365 + !(year & 3)) {
        day -= 365 + !(year & 3);
        ++year;
    }
    while (day >= month_length(month, year))
        day -= month_length(month++, year);
    two(where + 2, year);
    two(where + 5, month);
    two(where + 8, day + 1);
}

static inline void date_text(char *where)
{
    date_on(where, clock_date);
}

/* Strict ISO date. A trailing space is allowed for the command delimiter. */
static inline u16 iso_day(const char *s)
{
    if (text_length(s)<10 || s[0]!='2' || s[1]!='0' || s[4]!='-' || s[7]!='-' ||
        (s[10] && s[10]!=' ')) return 0xffff;
    u8 parts[3];
    for (u8 i=0;i<3;i++) {
        const char *p=s+2+3*i;
        if (p[0]<'0'||p[0]>'9'||p[1]<'0'||p[1]>'9') return 0xffff;
        parts[i]=10*(p[0]-'0')+p[1]-'0';
    }
    u8 y=parts[0],m=parts[1],d=parts[2];
    if (!m || m>12 || !d || d>month_length(m,y)) return 0xffff;
    u16 day=d-1;
    for (u8 i=0;i<y;++i) day+=365+!(i&3);
    for (u8 i=1;i<m;++i) day+=month_length(i,y);
    return day;
}

#endif
