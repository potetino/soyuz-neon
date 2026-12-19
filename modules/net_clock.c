#include "argon_net.h"
#include "calendar.h"
#include "tools_ui.h"

/* Both sources provide UTC or an explicit offset. The local zone is fixed,
   in whole hours, and lives for the session. Keep PIT deadlines monotonic. */


static u16 apply(u16 date, i16 minutes, u8 second)
{
    minutes += network_zone * 60;
    while (minutes < 0) { --date; minutes += 1440; }
    while (minutes >= 1440) { ++date; minutes -= 1440; }
    if (date > 36524) return DN_INVALID;
    clock_date = date;
    clock_hour = minutes / 60;
    clock_minute = minutes % 60;
    clock_second = second;
    clock_elapsed = 0;
    clock_manual = CLOCK_NETWORK;
    rtc_now = ((u32)clock_hour << 16) | ((u16)clock_minute << 8) | second;
    return DN_OK;
}

static u8 pair(const char *s)
{
    return (s[0] - '0') * 10 + s[1] - '0';
}

static u16 host_time(const char *s)
{
    static const char pattern[] = "EVM 20##-##-## ##:##:## +####";
    for (u8 i = 0; pattern[i]; ++i) {
        if (pattern[i] == '#' ? (s[i] < '0' || s[i] > '9') :
            s[i] != pattern[i] && !(i == 24 && s[i] == '-'))
            return DN_INVALID;
    }
    if (s[sizeof(pattern)-1]) return DN_INVALID;
    u8 y = pair(s+6), m = pair(s+9), d = pair(s+12);
    u8 h = pair(s+15), min = pair(s+18), sec = pair(s+21);
    u8 zh = pair(s+25), zm = pair(s+27);
    if (!m || m > 12 || !d || d > month_length(m, y) ||
        h > 23 || min > 59 || sec > 59 || zh > 14 || zm > 59 ||
        (zh == 14 && zm)) return DN_INVALID;
    u16 days = y * 365U + (y + 3) / 4 + d - 1;
    for (u8 i = 1; i < m; ++i)
        days += month_length(i, y);
    i16 offset = zh * 60 + zm;
    return apply(days, h * 60 + min + (s[24] == '-' ? offset : -offset), sec);
}

u16 net_clock(u16 op, void *arg)
{
    if (op == TIME_HOST) return host_time(arg);
    if (op == TIME_UNIX) {
        u32 seconds = *(u32 *)arg;
        if (seconds < 946684800UL) return DN_INVALID;
        seconds -= 946684800UL;
        u32 minutes = seconds / 60;
        return apply(minutes / 1440, minutes % 1440, seconds % 60);
    }
    if (op == TIME_ZONE) {
        const char *s = arg;
        u8 negative = *s == '-';
        if (negative || *s == '+') ++s;
        if (*s < '0' || *s > '9') return DN_INVALID;
        i16 hours = *s++ - '0';
        if (*s >= '0' && *s <= '9') hours = hours * 10 + *s++ - '0';
        if (*s || hours > (negative ? 12 : 14)) return DN_INVALID;
        network_zone = negative ? -hours : hours;
        return DN_OK;
    }
    return DN_INVALID;
}
