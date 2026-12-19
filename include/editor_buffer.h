#ifndef DN_EDITOR_BUFFER_H
#define DN_EDITOR_BUFFER_H

#include "storage.h"

enum EditorBufferOp {
    BUFFER_OPEN = 32, BUFFER_REPLACE, BUFFER_RESET, BUFFER_INFO, BUFFER_READ,
    BUFFER_EDIT, BUFFER_SAVE, BUFFER_RELEASE
};

typedef struct {
    u16 size, parent;
    char name[NAME_CAP];
    u8 dirty, untitled, device;
} EditorInfo;

typedef struct {
    void *bytes;
    u16 offset, length, remove;
} EditorSpan;

typedef struct {
    char name[NAME_CAP];
    u8 confirmed;
} EditorSave;
#endif
