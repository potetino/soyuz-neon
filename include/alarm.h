#ifndef DN_ALARM_H
#define DN_ALARM_H
#include "core.h"
#define ALARM_LIMIT 4
typedef struct {
    u16 target;
    u8 action, wait_next;
} AlarmJob;

typedef struct {
    u16 tick, missed_at, stop;
    u8 armed, ringing, audible, missed, skipped, personal;
    AlarmJob queue[ALARM_LIMIT];
} Alarm;
extern Alarm alarm_state;
extern u8 diagnostic;
extern const char dialog_ready[];
u8 editor_busy(void);
#endif
