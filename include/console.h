#ifndef DN_CONSOLE_H
#define DN_CONSOLE_H

#include "neon.h"

#define DN_VERSION "0.6"
#define DN_RELEASE_CODE 6
#define DN_BANNER  "ОС " DN_VERSION

#define TEXT_COLS 62
#define TEXT_ROWS 26
#define UI_TEXT_LEFT 26
#define UI_TEXT_TOP 49
#define UI_ROW_SCANS 8
#define LINE_MAX  96

enum UiRole { UI_REPLY, UI_COMMAND, UI_QUESTION,
              UI_TASK_BODY=4, UI_TASK_FOCUS, UI_TASK_BAR };

enum Key {
    KEY_NONE, KEY_ENTER = 13, KEY_BACKSPACE = 8, KEY_TAB = 9, KEY_ESCAPE = 27,
    KEY_LEFT = 1, KEY_RIGHT, KEY_UP, KEY_DOWN, KEY_DELETE, KEY_HOME, KEY_END,
    KEY_CONSOLE = 11, KEY_OVERRUN,
    KEY_TALK_UP = 14, KEY_TALK_DOWN, KEY_OPS_UP, KEY_OPS_DOWN, KEY_WINDOW_ABORT,
    KEY_APP_SAVE, KEY_APP_SAVE_AS, KEY_APP_OPEN, KEY_APP_NEW, KEY_APP_LANGUAGE, KEY_HELP, KEY_TASKS
};

u8 ui_list_digit(u8 row);
extern u8 ui_continued[TEXT_ROWS];
extern u8 language;
extern u8 clock_elapsed;
extern u16 clock_seconds;
extern u16 clock_quarters;

void video_init(void);
void ui_clear(void);
void ui_role(u8 role);
void ui_journal(u8 visible);
u8 ui_journal_open(void);
void ui_scroll(u8 right, i8 direction);
void ui_present(void);
void ui_operation(const char *label, const char *detail, u16 status);
void ui_put(char c);
void ui_write(const char *s, u16 length);
void ui_text(const char *s);
void ui_number(u16 n);
void ui_line(const char *s);
void ui_input(const char *line, u8 size, u8 cursor, u8 visible);
void ui_status(const char *s, u32 clock);
void ui_pointer(u16 x, u16 y, u8 visible);
u8 keyboard_poll(void);
void keyboard_sample(void);
void keyboard_enable(void);
void clock_init(void);
void clock_sample(void);
u32 clock_ticks(void);

#endif
