#ifndef DN_V2_FILE_H
#define DN_V2_FILE_H

#include "volume2.h"

static inline u16 v2_named(u16 parent, const char *name, u16 op, VolumeRequest *item)
{
    item->parent = parent;
    text_copy(item->name, name, sizeof(item->name));
    return volume_call(op, item);
}

static inline u16 v2_small(VolumeRequest *file, void *bytes, u16 capacity)
{
    if (file->kind != V2_FILE)
        return DN_FORMAT;
    if (file->bytes > capacity)
        return DN_FULL;
    file->offset = 0;
    file->count = file->bytes;
    file->buffer = bytes;
    u16 status = file->count ? volume_call(V2_READ, file) : DN_OK;
    if (!status && crc16(CRC_START, bytes, file->count) != file->crc)
        return DN_CRC;
    return status;
}

/* A single-sector, validated payload in resident memory. */
static inline u16 v2_store(u16 parent, const char *name, void *bytes, u16 length, u16 flags)
{
    VolumeRequest output = {.bytes = length, .buffer = bytes, .count = length, .flags = flags};
    if (length > SECTOR_BYTES)
        return DN_INVALID;
    u16 status = v2_named(parent, name, V2_BEGIN, &output);
    if (status)
        return status;
    if (length)
        status = volume_call(V2_WRITE, &output);
    if (!status)
        status = volume_call(V2_PUBLISH, 0);
    if (status)
        volume_call(V2_CANCEL, 0);
    return status;
}

static inline u16 v2_discard_on(u8 device, u16 root)
{
    u16 current = root;
    while (current) {
        VolumeRequest item = {.parent = current};
        u16 status = volume_on(device, V2_NEXT, &item);
        if (!status && item.kind == V2_DIRECTORY) {
            current = item.id;
        } else {
            if (status == DN_MISSING) {
                item.id = current;
                status = volume_on(device, V2_GET, &item);
                current = current == root ? 0 : item.parent;
            }
            if (!status)
                status = volume_on(device, V2_REMOVE, &item);
            if (status)
                return status;
        }
        keyboard_sample();
    }
    return DN_OK;
}
static inline u16 v2_discard_tree(u16 root)
{
    return v2_discard_on(PRIMARY, root);
}
#endif
