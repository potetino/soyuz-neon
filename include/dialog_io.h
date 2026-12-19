#ifndef DN_DIALOG_IO_H
#define DN_DIALOG_IO_H
#include "abi.h"
#include "language.h"
enum Pending { P_NONE, P_PICK, P_CONFIRM, P_RESET, P_DISK };
enum DialogIO { IO_ERROR=1, IO_OBJECT, IO_CONFIRM, IO_OTHER };
typedef struct { const Goal *goal; u8 clear; } OtherAction;
extern Goal unresolved;
extern u8 pending_call, target_disk;
extern u16 job_delay;
extern char copy_name[NAME_CAP];
void select_ref(const FileRef *ref);
void begin_confirmation(u8 kind, u8 operation);
#define STEP_DELAY 144
#endif
