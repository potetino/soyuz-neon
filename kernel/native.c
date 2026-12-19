#include "native.h"

u8 native_tasks;
u8 native_capture, native_key;
extern u16 native_resume(NativeContext *context, u16 previous);

u16 native_load(u16 owner, const BankRef *ref, const FileRef *file)
{
    u16 previous;
    u16 status = bank_map(owner, ref, 0, &previous);
    if (!status) {
        for (u16 off = 0; off < BANK_BYTES; off += SECTOR_BYTES) {
            memset((void *)(APERTURE + off), 0, SECTOR_BYTES);
            keyboard_sample();
        }
        status = fs_load(file, (void *)APERTURE, BANK_BYTES);
        bank_restore(previous);
    }
    return status;
}

u16 native_run(u16 owner, const BankRef *ref, NativeContext *context)
{
    u16 previous;
    u16 status = bank_map(owner, ref, 0, &previous);
    if (status)
        return status;
    u16 window = MMIO16(UR6);
    u16 trap = native_resume(context, previous);
    return trap || context->ur6 != window ? DN_IO : DN_OK;
}

u16 native_print(u16 owner, const BankRef *ref, u16 addr, u16 bytes)
{
    u16 previous;
    u16 status = bank_map(owner, ref, 0, &previous);
    if (!status) {
        const char *text = (const void *)addr;
        for (u16 i = 0; i < bytes; ++i)
            if (text[i] < ' ' && text[i] != '\n') {
                status = DN_INVALID;
                break;
            }
        if (!status)
            ui_write(text, bytes);
        bank_restore(previous);
    }
    return status;
}

void native_log(const char *name, u16 status)
{
    char saved[NAME_CAP];
    text_copy(saved, name, sizeof(saved));
    ui_operation("ЗАДАЧА", saved, status);
}
