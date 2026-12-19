#ifndef DN_NATIVE_H
#define DN_NATIVE_H

#define NATIVE_FORMAT 1
#define NATIVE_ABI 1
#define NATIVE_HEADER 24
#define NATIVE_TEXT (APERTURE + NATIVE_HEADER)
#define NATIVE_TOP (APERTURE + BANK_BYTES)
#define NATIVE_STACK_MIN 64
#define NATIVE_STACK_MAX 2048

#define NATIVE_SYSINFO 1
#define NATIVE_MEMINFO 2
#define NATIVE_PUT 19
#define NATIVE_YIELD 20
#define NATIVE_EXIT 21
#define NATIVE_SLEEP 22
#define NATIVE_KEY 23
#define NATIVE_VIEW 24
#define NATIVE_DISK 25
#define NATIVE_MUTE 26
#define NATIVE_PULSE 27
#define NATIVE_NUMBER 28
#define NATIVE_TICKS 29
#define NATIVE_NOTE 30
#define NATIVE_BAR 31
#define NATIVE_CONSOLE 1
#define NATIVE_INFO 2
#define NATIVE_GALLERY 4
#define NATIVE_STREAM 8
#define NATIVE_SCREEN 16
#define NATIVE_FILES 32
#define NATIVE_ARGON 64
#define NATIVE_PUBLIC (NATIVE_ARGON | NATIVE_CONSOLE | NATIVE_INFO | NATIVE_SCREEN | NATIVE_FILES)
#define NATIVE_RIGHTS (NATIVE_PUBLIC | NATIVE_GALLERY | NATIVE_STREAM)

#define NC_SP 12
#define NC_PC 14
#define NC_PSW 16
#define NC_UR6 18

#ifndef __ASSEMBLER__
#include "banks.h"
#include "storage.h"

#define NATIVE_OWNER_FIRST 16u
#define NATIVE_TASK_LIMIT 4u

enum NativeModuleOp { NATIVE_START, NATIVE_STEP, NATIVE_CANCEL, NATIVE_LIST, NATIVE_STOP,
                      NATIVE_CONTROL, NATIVE_RETURN_INPUT, NATIVE_START_PACKAGE };
enum NativeTaskState { TASK_EMPTY, TASK_READY, TASK_ASLEEP, TASK_STOPPING };
enum NativeCapture { NATIVE_NO_CAPTURE, NATIVE_MANUAL, NATIVE_LANGUAGE };

typedef struct {
    FileRef file;
    u8 mode;
} NativeControl;

typedef struct {
    BankRef bank;
    char name[NAME_CAP];
    u8 state;
} NativeTaskInfo;

typedef struct {
    BankRef bank;
    u8 slot, force;
} NativeStop;

typedef struct {
    u32 lba;
    u16 sectors;
    char name[NAME_CAP];
    u8 device;
} NativePackage;

typedef struct {
    u16 r[6], sp, pc, psw, ur6;
} NativeContext;

typedef struct {
    u16 magic[2], format, abi, text, data, bss, entry, stack, banks, rights, reserved;
} NativeHeader;

/* NATIVE_STREAM stores the CRC of text and data in reserved. Its entry
 * receives the drive in r0, payload LBA in r1 (low) and r2 (high), and its
 * sector count in r3. The payload follows the sector-padded resident part. */

_Static_assert(sizeof(NativeHeader) == NATIVE_HEADER, "DNEX header");
_Static_assert(offsetof(NativeContext, sp) == NC_SP && offsetof(NativeContext, pc) == NC_PC &&
               offsetof(NativeContext, psw) == NC_PSW && offsetof(NativeContext, ur6) == NC_UR6,
               "Native context layout");

extern u8 native_tasks;
extern u8 native_capture, native_key;
u16 native_load(u16 owner, const BankRef *ref, const FileRef *file);
u16 native_run(u16 owner, const BankRef *ref, NativeContext *context);
u16 native_print(u16 owner, const BankRef *ref, u16 addr, u16 bytes);
void native_log(const char *name, u16 status);
#endif
#endif
