#ifndef DN_PANEL_H
#define DN_PANEL_H

#include "neon.h"

enum PanelOp { PANEL_START, PANEL_UPDATE, PANEL_DEVICES };
enum PanelDevice { PANEL_ABSENT, PANEL_FOUND, PANEL_READY };
enum PanelEvent {
    PANEL_FD_READ = 4, PANEL_REQUEST = 8
};

typedef struct {
    u8 fd[2], a2, argon, mouse, network, playing, checking;
    u8 language_ready, events, rebuild;
} PanelStatus;

extern PanelStatus panel;
u16 clock_panel_tick(void);

#endif
