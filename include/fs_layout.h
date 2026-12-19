#ifndef DN_FS_LAYOUT_H
#define DN_FS_LAYOUT_H

#include "volume2.h"

enum LayoutOp { LAYOUT_FIND, LAYOUT_LINE, LAYOUT_PACKAGE };

typedef struct {
    const char *path;
    VolumeRequest item;
    u16 root;
    u8 device;
} LayoutPath;

static inline u8 bitmap_name(const char *name)
{
    while (*name && *name != '.')
        ++name;
    return text_equal(name, ".BMP") || text_equal(name, ".БМП");
}

#endif
