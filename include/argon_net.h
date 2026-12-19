#ifndef DN_ARGON_NET_H
#define DN_ARGON_NET_H
#include "module.h"

enum NetOp { NET_LINE, NET_STEP, NET_CANCEL, NET_DRAW, NET_HOST };
enum ClockOp { TIME_ZONE, TIME_HOST, TIME_UNIX };
u16 net_clock(u16 op, void *arg);
extern i16 network_zone;
typedef struct {
    const char *line;
    u8 playing, active;
} NetCommand;
#endif
