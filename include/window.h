#ifndef DN_WINDOW_H
#define DN_WINDOW_H

#include "console.h"
#include "status.h"
#include "storage.h"

/* The outer frame occupies the main text area, leaving the status strip live. */
#define WINDOW_BODY 2
#define WINDOW_LAST_BODY 22
#define WINDOW_ACTIONS 23
#define WINDOW_MESSAGE 24
#define WINDOW_INSIDE (TEXT_COLS - 2)
#define WINDOW_DATA PRIMARY

enum WindowMode { WIN_INACTIVE, WIN_MANUAL, WIN_LANGUAGE, WIN_BACKGROUND };
enum WindowOp { WIN_START, WIN_STEP, WIN_LINE, WIN_SHOW_DIALOG, WIN_REDRAW, WIN_FILES_FOOTER, WIN_TITLE, WIN_PICK, WIN_MENU, WIN_INSPECT, WIN_CLOSE_GROUP };
enum WindowAppOp { WIN_OPEN = 16, WIN_EVENT, WIN_DRAW, WIN_CLOSE, WIN_SAVE, WIN_RELEASE,
                   WIN_RESUME, WIN_APP_LINE, WIN_FILE_ACTION, WIN_LOCATION, WIN_SUSPEND, WIN_BACKGROUND_TICK };

typedef struct {
    u16 id, parent;
    u8 device, view;
} WindowFile;

typedef struct {
    u8 module, mode;
    const void *file; /* WindowFile or a search expression on the resident stack. */
    u16 utility;
} WindowStart;

typedef struct {
    u8 key, row, col, button, next;
    WindowFile file;
} WindowEvent;

enum WindowNext { WINDOW_STAY, WINDOW_TEXT, WINDOW_EXEC, WINDOW_BITMAP, WINDOW_SEARCH, WINDOW_FOLDER };
enum WindowFileView { WINDOW_REVEAL = 2 };

typedef struct {
    const char *line;
    WindowEvent *event;
} WindowLine;

typedef struct {
    WindowEvent *event;
    const char *target, *argument;
    u8 key, reply, select_volume;
} WindowFileAction;

extern u8 window_active;
u16 window_request(u16 op, void *arg);
void ui_window_row(u8 row, const char *line, u8 tone, i16 caret);
void ui_window_restore(void);
void ui_video_line(u16 y, const u16 *line);

static inline void window_row(u8 row, const char *text, u8 tone, i16 caret)
{
    char line[TEXT_COLS + 1];
    u8 i = 1;
    line[0] = '|';
    while (*text && i < TEXT_COLS - 1)
        line[i++] = *text++;
    while (i < TEXT_COLS - 1)
        line[i++] = ' ';
    line[i++] = '|';
    line[i] = 0;
    ui_window_row(row, line, tone, caret < 0 ? -1 : caret + 1);
}

/* Shared rhythm for the 60-column utility windows. */
static inline void section(u8 row, const char *caption)
{
    window_row(row, caption, UI_COMMAND, -1);
}
#endif
