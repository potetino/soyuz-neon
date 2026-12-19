#include "banks.h"
#include "module.h"
#include "storage.h"
#include "module_key.h"


typedef struct {
    u16 signature[2], slot, version;
    u16 key_low, key_high, reserved, crc;
} Footer;

_Static_assert(sizeof(Footer) == MODULE_FOOTER, "Kernel module footer");
_Static_assert(MODULE_SECTORS * SECTOR_BYTES == BANK_BYTES, "Kernel module slots");

static BankRef modules[MOD_COUNT];

static u16 location(u16 module, u16 *first, u16 *count)
{
    u16 *index = (void *)APERTURE;
    u16 status = ide_read_lba(MODULE_BASE_LBA, index);
    if (status)
        return status;
    if (index[0] != 0x494b || index[1] != 0x5844 || index[2] != 1 || index[3] != MOD_COUNT)
        return DN_FORMAT;
    if (crc16(CRC_START, index, SECTOR_BYTES - 2) != index[SECTOR_BYTES / 2 - 1])
        return DN_CRC;
    *first = index[4 + module * 2];
    *count = index[5 + module * 2];
    if (!*count || *count > MODULE_SECTORS)
        return DN_FORMAT;
    if (!(*first > MODULE_BASE_LBA && *first <= MODULE_END_LBA - *count) &&
        !(*first >= MODULE_AFTER_KERNEL && *first <= MODULE_BASE_LBA - *count) &&
        !(*first >= MODULE_EXTRA_LBA && *first <= MODULE_EXTRA_END - *count))
        return DN_FORMAT;
    return DN_OK;
}

static u16 load(u16 module, BankRef *ref)
{
    BankRef scratch;
    u16 status = bank_claim(MODULE_OWNER, 1, &scratch);
    if (status)
        return status;
    u16 previous;
    status = bank_map(MODULE_OWNER, &scratch, 0, &previous);
    if (!status) {
        u8 *bytes = (void *)APERTURE;
        u16 first, count;
        status = location(module, &first, &count);
        u16 crc = CRC_START;
        for (u16 i = 0; !status && i < count; ++i) {
            u8 *sector = bytes + i * SECTOR_BYTES;
            status = ide_read_lba(first + i, sector);
            if (!status)
                crc = crc16(crc, sector, i + 1 == count ? SECTOR_BYTES - 2 : SECTOR_BYTES);
            keyboard_sample();
        }
        if (!status) {
            u16 end = count * SECTOR_BYTES;
            const Footer *footer = (const void *)(bytes + end - MODULE_FOOTER);
            if (footer->signature[0] != 0x4d4b || footer->signature[1] != 0x444f ||
                footer->slot != module || footer->version != 1 || footer->reserved ||
                footer->key_low != (u16)MODULE_KEY || footer->key_high != (u16)(MODULE_KEY >> 16))
                status = DN_FORMAT;
            else if (crc != footer->crc)
                status = DN_CRC;
            if (!status)
                memset(bytes + end - MODULE_FOOTER, 0, BANK_BYTES - end + MODULE_FOOTER);
        }
        bank_restore(previous);
    }
    if (status)
        bank_release(MODULE_OWNER, &scratch);
    else
        *ref = scratch;
    return status;
}

u16 module_call(u16 module, u16 op, void *args)
{
    stack_check();
    if (module >= MOD_COUNT)
        return DN_INVALID;
    BankRef *ref = &modules[module];
    if (!ref->serial) {
        u16 status = load(module, ref);
        if (status)
            return status;
    }
    u16 previous;
    u16 status = bank_map(MODULE_OWNER, ref, 0, &previous);
    if (!status) {
        u16 (*entry)(u16, void *) = (void *)APERTURE;
        u16 parent = current_module;
        current_module = module + 1;
        status = entry(op, args);
        stack_check();
        current_module = parent;
        bank_restore(previous);
    }
    return status;
}

void module_drop(u16 module)
{
    if (module < MOD_COUNT && modules[module].serial) {
        bank_release(MODULE_OWNER, &modules[module]);
        modules[module].serial = 0;
    }
}
