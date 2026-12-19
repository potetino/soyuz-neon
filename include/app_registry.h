#ifndef DN_APP_REGISTRY_H
#define DN_APP_REGISTRY_H

#include "storage.h"

enum RegistryOp { REG_LIST, REG_FIND, REG_SCRIPT, REG_COMMAND, REG_DESCRIBE, REG_UTILITY };
enum RegistryTarget { REG_WINDOW = 1, REG_LEGACY, REG_LOCAL };

typedef struct {
    const char *name;
    FileRef file;
    u16 local, utility;
    u8 target, window;
} RegistryLaunch;

#endif
