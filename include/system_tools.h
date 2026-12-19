#ifndef DN_SYSTEM_TOOLS_H
#define DN_SYSTEM_TOOLS_H

#include "neon.h"

enum Utility { UTIL_SETTINGS = 1, UTIL_MONITOR, UTIL_DISK, UTIL_INSTALL, UTIL_LOAD = 64 };

#define CLOCK_NETWORK 2
extern u8 clock_hour, clock_minute, clock_second, clock_manual;
extern u16 clock_date;
extern u8 system_locale, system_sound, system_mouse, screen_mono;
void console_palette(void);

#endif
