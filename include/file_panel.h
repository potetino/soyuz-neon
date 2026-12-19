#ifndef DN_FILE_PANEL_H
#define DN_FILE_PANEL_H

#include "storage.h"

#define PAGE_ROWS 13
#define FIRST_ROW 6
#define PANEL_WIDTH 29

enum Action { VIEW = '3', EDIT_TEXT, COPY_FILE, MOVE_FILE, RENAME_FILE, DELETE_FILE, MAKE_DIR, EXECUTE = '0' };

typedef struct {
    u32 bytes;
    u16 id;
    u8 kind;
    char name[NAME_CAP];
} Item;

/* Passed on the resident stack, never point into a switched-out bank. */
typedef struct {
    u8 pending, copying;
    char input[NAME_CAP], message[61];
} FileFooter;

#endif
