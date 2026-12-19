#ifndef DN_TOOLS_UI_H
#define DN_TOOLS_UI_H

#include "volume2.h"

enum ToolMode { TOOL_NONE, TOOL_BROWSE, TOOL_EDIT, TOOL_COPY };
enum ToolOp {
    TOOL_OPEN, TOOL_LINE, TOOL_KEY, TOOL_ESCAPE, TOOL_TICK, TOOL_REFRESH,
    TOOL_TRANSFER_BEGIN, TOOL_TRANSFER_STEP, TOOL_TRANSFER_CANCEL
};

typedef struct {
    VolumeRequest source;
    u16 parent, flags;
    u8 destination;
    char name[NAME_CAP];
} BrowserTransfer;

typedef struct {
    u16 id, parent;
    u8 from_browser, device;
} EditorOpen;

extern u8 tool_mode;

static inline const char *tool_arg(const char *line, const char *verb)
{
    while (*verb && lower(*line) == (u8)*verb) {
        ++line;
        ++verb;
    }
    if (*verb || (*line && *line != ' '))
        return 0;
    while (*line == ' ')
        ++line;
    return line;
}

static inline u8 tool_word(const char *line, const char *verb)
{
    const char *tail = tool_arg(line, verb);
    return tail && !*tail;
}

static inline const char *tool_name(const char *line, char *name)
{
    u8 n = 0;
    while (*line && *line != ' ' && n < NAME_CAP - 1)
        name[n++] = upper(*line++);
    name[n] = 0;
    if ((*line && *line != ' ') || !fs_name(name))
        return 0;
    while (*line == ' ')
        ++line;
    return line;
}

static inline void tool_number(u32 value)
{
    char digits[10];
    u8 n = 0;
    do {
        u32 rest = value / 10;
        digits[n++] = '0' + (u8)(value - rest * 10);
        value = rest;
    } while (value);
    while (n)
        ui_put(digits[--n]);
}

#endif
