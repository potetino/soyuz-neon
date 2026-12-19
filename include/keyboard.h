#ifndef DN_KEYBOARD_H
#define DN_KEYBOARD_H
#include "console.h"

typedef struct { u8 keys[32], put, take, dropped; } KeyQueue;
extern KeyQueue keyboard_queue;

static inline void keyboard_enqueue(u8 key)
{
    KeyQueue *q = &keyboard_queue;
    u8 next = (q->put + 1) & 31;
    if (next == q->take)
        q->dropped = 1;
    else {
        q->keys[q->put] = key;
        q->put = next;
    }
}

static inline u8 keyboard_dequeue(void)
{
    KeyQueue *q = &keyboard_queue;
    if (q->dropped) {
        q->dropped = 0;
        q->take = q->put;
        return KEY_OVERRUN;
    }
    if (q->take == q->put)
        return KEY_NONE;
    u8 key = q->keys[q->take];
    q->take = (q->take + 1) & 31;
    return key;
}
#endif
