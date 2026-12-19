#ifndef DN_ALIAS_H
#define DN_ALIAS_H

#include "tools_ui.h"
#include "dialogue.h"

#include "desk.h"
static inline u8 group_candidate(const char *s)
{
    while (*s==' ') ++s;
    u8 c=lower(*s);
    if (c!='з' && c!='с' && (c!='п' || lower(s[1])!='о' || lower(s[2])!='ж')) return 0;
    for (;*s;s++)
        if (*s==' ' && lower(s[1])=='в' && lower(s[2])=='с' && lower(s[3])=='е') return 1;
    return 0;
}

typedef struct {
    const char *phrase, *command;
} Alias;

static inline u8 emit(char *out, const char *verb, const char *argument)
{
    u16 n = text_length(verb);
    if (n + (*argument != 0) + text_length(argument) > LINE_MAX)
        return 0;
    memcpy(out, verb, n);
    if (*argument)
        out[n++] = ' ';
    text_copy(out + n, argument, LINE_MAX + 1 - n);
    return 1;
}

/* Longest prefix first. Arguments keep the original case, punctuation and spacing. */
static inline u8 rewrite(const Alias *rules, u16 count, const char *line, char *out)
{
    u8 first = lower(*line);
    u16 low = 0, high = count;
    while (low < high) {
        u16 mid = (low + high) / 2;
        if ((u8)rules[mid].phrase[0] < first)
            low = mid + 1;
        else
            high = mid;
    }
    for (u16 i = low; i < count && (u8)rules[i].phrase[0] == first; ++i) {
        const char *rest = tool_arg(line, rules[i].phrase);
        const char *verb = rules[i].command;
        u8 takes_argument = *verb == 1;
        if (rest && (*rest != 0) == takes_argument)
            return emit(out, verb + takes_argument, rest);
    }
    return 0;
}

#define REWRITE(group, line, out) rewrite(group##_aliases, sizeof(group##_aliases) / sizeof(Alias), line, out)
#endif
