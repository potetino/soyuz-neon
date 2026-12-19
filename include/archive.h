#ifndef DN_ARCHIVE_H
#define DN_ARCHIVE_H

#include "volume2.h"

#define ARCHIVE_DEPTH 16
#define ARCHIVE_RAW 0x8000

enum ArchiveOp { ARCHIVE_BEGIN, ARCHIVE_STEP, ARCHIVE_CANCEL };
enum ArchiveUtility { UTIL_ARCHIVE = 1, UTIL_BACKUP };

typedef struct {
    VolumeRequest source;
    u16 parent;
    char name[NAME_CAP];
    u8 check_only;
} ArchiveJob;

typedef struct {
    u8 kind, depth;
    u16 crc;
    u32 length;
    char name[NAME_CAP];
} ArchiveEntry;

_Static_assert(sizeof(ArchiveEntry) == 22, "DAR record layout");

#endif
