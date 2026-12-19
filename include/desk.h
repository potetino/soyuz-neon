#ifndef DN_DESK_H
#define DN_DESK_H
#include "window.h"
enum { DESK_SWITCH, DESK_POP, DESK_MENU, DESK_LABELS, DESK_FILES, DESK_CONTAINS, DESK_NAME, DESK_LIST, DESK_CLEAR };
typedef struct { u8 id, parent, utility, mode; } Place;
typedef struct { Place item; u8 target, fresh, file; } Switch;
typedef struct { const char *input; char *out; u16 parent; } Incoming;
#define DN_GROUP 0x7100
#define REBOOT_FORMS "перезагрузка\0перезагрузись\0перезагрузи\0перезагрузи компьютер\0перезагрузи систему\0" \
                     "перезагрузи неон\0перезагрузить компьютер\0перезапусти компьютер\0reboot\0"
extern u8 group_wait;
extern u8 parked, parked_argon, transfer_active, play_ended, chooser;
#define CONTEXT_COUNT (native_tasks+parked+!!window_active+transfer_active)
#endif
