#ifndef DN_ABI_H
#define DN_ABI_H

#include "runtime.h"

#define DN_ABI_MAJOR 1
#define DN_ABI_MINOR 2

enum Operation {
    SYSINFO = 1, MEMINFO, DEVLIST, VOLLIST, FILELIST, FILESTAT, OPEN, READ, WRITE,
    CLOSE, COPY, RENAME, DELETE, TASKLIST, EXEC, WAIT, CANCEL, CLOCK
};
enum Flags { CALL_PREPARE = 1, CALL_APPROVED = 2 };

typedef struct {
    u16 volume, slot, offset, length, flags, value;
    char name[NAME_CAP];
    FileRef ref;
    Block buffer;
    u16 info[4];
} Mailbox;

_Static_assert(sizeof(Mailbox) == 574, "DN ABI v1 mailbox");

extern Mailbox abi_mailbox;
u16 service(u16 op);
void service_abort(void);
u16 kernel_syscall(u16 operation, Mailbox *mailbox, u16 size);

#endif
