#ifndef DN_KNOWLEDGE_H
#define DN_KNOWLEDGE_H

#include "language.h"
#include "runtime.h"
#include "module.h"

#define DEVICE_NAME 12
#define KNOW_NAME 16
#define DRIVER_REPLY 40
#define SKILL_STEPS 8

typedef struct {
    u16 magic[2], version, start, end, vector, ram, signature, min_version;
    u8 probe, status;
    char id[DEVICE_NAME], word[KNOW_NAME], reply[DRIVER_REPLY];
} DriverPackage;

typedef struct {
    const DriverPackage *package;
    u16 *version;
} DriverProbe;

u16 driver_package_validate(const DriverPackage *package);
u16 driver_package_probe(const DriverPackage *package, u16 *version);

static inline u16 driver_validate(const DriverPackage *package)
{
    return module_call(MOD_DIAGNOSTICS, DIAG_DRIVER_CHECK, (void *)package);
}

static inline u16 driver_probe(const DriverPackage *package, u16 *version)
{
    DriverProbe request = {.package = package, .version = version};
    return module_call(MOD_DIAGNOSTICS, DIAG_DRIVER_PROBE, &request);
}

u16 know_load(void);
u16 know_snapshot(void);
u8 know_alias(const char *word);
u8 know_handle(const Phrase *phrase);
u8 know_pending(void);
u8 know_running(void);
u8 know_waiting(void);
void know_step(void);
void know_abort(void);
void know_answer(u8 yes);
u16 know_dispatch(u8 action);

#endif
