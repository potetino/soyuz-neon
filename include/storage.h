#ifndef DN_STORAGE_H
#define DN_STORAGE_H

#include "core.h"
#include "status.h"

#define VOLUME_COUNT 3
#define PRIMARY 0
#define FD0_VOLUME 1
#define FD1_VOLUME 2
#define FD1_SECTORS 1600
#define CATALOG_COUNT 16
#define NAME_CAP 14
#define CRC_START 0xffff
#define ATA_FLUSH_VALID 0x5000

enum FileType { FT_TEXT = 1, FT_GAME, FT_SYSTEM, FT_APP, FT_DRIVER };
enum FileFlags { FF_SYSTEM = 1 };

typedef union {
    u16 words[SECTOR_BYTES / 2];
    u8 bytes[SECTOR_BYTES];
} Block;

typedef struct {
    char name[NAME_CAP];
    u8 type, flags;
    u16 parent, length, crc, id;
} File;

typedef struct {
    u16 serial;
    File file;
    u8 volume;
} FileRef;

typedef struct {
    FileRef source;
    File previous;
    char target[NAME_CAP];
    u16 serial;
    u8 overwrite, destination;
} Edit;

_Static_assert(sizeof(File) == 24, "DN file references retain their ABI size");

static inline const char *volume_name(u8 device)
{
    if (device == PRIMARY)
        return "Системный диск (IDE/CF)";
    return device == FD0_VOLUME ? "Диск 0" : "Диск 1";
}

/* Last failed 765 transaction, kept outside the banked window. */
enum FdPhase { FD_IDLE, FD_SETUP, FD_HOME, FD_SEEK, FD_READING, FD_WRITING };
extern u8 fd_phase, fd_result[7], fd_unit;
extern u16 fd_block;

u16 fd_sector(u8 device, u16 lba, void *data, u8 write);
static inline u16 fd_read_lba(u8 device, u16 lba, void *data)
{
    return fd_sector(device, lba, data, 0);
}
u16 disk_identify(u16 *low, u16 *high, u16 *features);
u16 ide_read_lba(u32 lba, void *data);
u16 ide_write_data(u32 lba, const void *data);
u16 ide_sync(void);
u16 fs_mount(u8 volume);
u16 fs_health(u8 volume);
u16 fs_free(void);
u8 fs_name(const char *name);
u16 fs_lookup(u8 volume, const char *name, FileRef *out);
u16 fs_lookup_at(u16 parent, const char *name, FileRef *out);
u16 fs_ref_id(u8 volume, u16 id, FileRef *out);
u16 fs_next_reference(u8 device, u16 *after, FileRef *ref);
u16 fs_reference(u8 volume, u8 slot, FileRef *out);
u16 fs_check(const FileRef *ref);
u16 fs_read(const FileRef *ref, u16 pos, void *buf, u16 len);
u16 fs_load(const FileRef *ref, void *buf, u16 capacity);
u16 fs_prepare(Edit *edit, const FileRef *ref, const char *target, u8 destination);
u16 fs_copy(const Edit *edit, u8 confirmed);
u16 fs_step(void);
u8 fs_copying(void);
void fs_cancel(void);
u16 fs_edit(const Edit *edit, u8 remove, u8 confirmed);
u16 fs_store(u16 parent, const char *name, const void *bytes, u16 size, u8 overwrite);
u16 fs_write_small(const char *name, const void *bytes, u16 size, u8 overwrite);

#endif
