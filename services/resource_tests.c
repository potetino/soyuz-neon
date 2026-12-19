#include "module.h"
#include "storage.h"

static u8 active;

static void begin_resource_check(u16 ram_only)
{
    u16 status = module_call(MOD_DIAGNOSTICS, DIAG_START, (void *)ram_only);
    if (status)
        dialog_report(status);
    else
        active = 1;
}

void resource_tests_start(void) { begin_resource_check(0); }
void ram_test_start(void) { begin_resource_check(1); }

u8 resource_tests_active(void)
{
    return active;
}

u8 resource_tests_step(u8 key)
{
    if (!active)
        return 0;
    u16 status = module_call(MOD_DIAGNOSTICS, DIAG_STEP, (void *)(u16)key);
    if (status != DN_BUSY) {
        active = 0;
        module_drop(MOD_DIAGNOSTICS);
    }
    return 1;
}
