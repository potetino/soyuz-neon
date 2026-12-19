#ifndef SN_SEMANTIC_FRAME_H
#define SN_SEMANTIC_FRAME_H
#include "personal.h"
#include "dialogue.h"
/* Transport across UR6 only in resident RAM or on the stack. */
enum { REMIND=1, SHIFT, BUY, DUTY, SPENT, ASK_CLOCK, ASK_NOTE, ASK_AMOUNT, ASK_ITEM, ASK_SAVE, ASK_SHIFT, ASK_WORD };
enum { NO_TIME=0xffff, WORK_TIME=0xfffe };
typedef struct {
    u16 at,day; /* Absolute calendar day + 1, zero while parsing an omitted date. */
    u8 intent,missing;
    char text[LINE_MAX+1], cost[6];
} Frame;
typedef struct {const char *line;Frame *frame;} Parse;
#endif
