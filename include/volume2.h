#ifndef DN_VOLUME2_H
#define DN_VOLUME2_H

#include "module.h"
#include "storage.h"

#define V2_BASE 1024UL
#define V2_MAX_SLOTS 4096
#define V2_MAX_SECTORS 0x10000000UL
#define V2_SYSTEM 1
#define V2_CORE 2
#define V2_DRIVES 6
typedef struct {u32 base,span;} Slice;
enum PartOp { PART_COUNT=100, PART_MOUNT, PART_LAYOUT, PART_CREATE, PART_FORMAT };

enum VolumeOp {
    V2_MOUNT, V2_INFO, V2_GET, V2_FIND, V2_NEXT, V2_READ, V2_MKDIR, V2_RENAME,
    V2_REMOVE, V2_BEGIN, V2_WRITE, V2_PUBLISH, V2_CANCEL, V2_MOVE, V2_SCAN, V2_EXTENT, V2_PANEL, V2_ACCESS,
    /* Verified directory record plus volume-relative first sector, for boot tables. */
    V2_LOCATE,
    /* Disk UI only. Start at id 0, retain id and offset until id == count. */
    V2_SPACE_STEP
};
enum VolumeKind { V2_DELETED, V2_FILE, V2_DIRECTORY };
enum VolumeFlag { V2_REPLACE = 1 };

typedef struct {
    u32 offset, bytes;
    void *buffer;
    u16 id, parent, count, kind, flags, crc, serial;
    char name[NAME_CAP];
    u8 device;
} VolumeRequest;

static inline u16 volume_call(u16 op, VolumeRequest *request)
{
    if (request)
        request->device = PRIMARY;
    return module_call(MOD_VOLUME, op, request);
}

static inline u16 volume_on(u8 device, u16 op, VolumeRequest *request)
{
    request->device = device;
    return module_call(MOD_VOLUME, op, request);
}

static inline u16 volume_end(u8 device, u16 op)
{
    VolumeRequest end;
    return volume_on(device, op, &end);
}
#endif
