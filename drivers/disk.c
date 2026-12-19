#include "storage.h"
#include "module.h"
#include "panel.h"

#define WAIT_LIMIT 20000
#define FD_SERVICE() keyboard_sample()
#define FD765_IO
#include "fd765.h"

static u16 ide_wait(u8 mask, u8 wanted, u8 check_error)
{
    for (u16 left = WAIT_LIMIT; left; --left) {
        if ((left & 127) == 0)
            keyboard_sample();
        u8 s = MMIO8(IDE_STATUS);
        if (s == 0 || s == 0377)
            return DN_NO_MEDIA;
        if (!(s & ATA_BUSY)) {
            if (check_error && (s & (ATA_ERR | ATA_FAULT)))
                return DN_IO;
            if ((s & mask) == wanted)
                return DN_OK;
        }
    }
    return DN_TIMEOUT;
}

static u16 ide_begin(u32 sector, u8 command)
{
    if (sector > 0x0fffffffUL)
        return DN_INVALID;
    if (MMIO8(IDE_STATUS) == (IDE_STATUS & 0377) &&
        MMIO8(IDE_COUNT) == (IDE_COUNT & 0377) &&
        MMIO8(IDE_LBA0) == (IDE_LBA0 & 0377))
        return DN_NO_MEDIA;
    u16 result = ide_wait(ATA_READY, ATA_READY, 0);
    if (result)
        return result;
    MMIO16(IDE_HEAD) = ATA_LBA | (u16)(sector >> 24);
    MMIO16(IDE_COUNT) = 1;
    MMIO16(IDE_LBA0) = (u8)sector;
    MMIO16(IDE_LBA1) = (u8)(sector >> 8);
    MMIO16(IDE_LBA2) = (u8)(sector >> 16);
    MMIO16(IDE_STATUS) = command;
    /* Multiple status reads allow the selected device to assert BSY. */
    for (u8 wait = 0; wait < 4; ++wait)
        (void)MMIO8(IDE_STATUS);
    return ide_wait(ATA_DRQ, ATA_DRQ, 1);
}

u16 ide_read_lba(u32 lba, void *data)
{
    if ((u16)data & 1)
        return DN_INVALID;
    u16 result = ide_begin(lba, ATA_READ);
    if (result)
        return result;
    u16 *out = data;
    for (u16 i = 0; i < SECTOR_BYTES / 2; ++i) {
        if ((i & 63) == 0)
            keyboard_sample();
        out[i] = MMIO16(IDE_DATA);
    }
    return ide_wait(ATA_READY | ATA_DRQ, ATA_READY, 1);
}

u16 disk_identify(u16 *low, u16 *high, u16 *features)
{
    u16 status = ide_begin(0, ATA_IDENTIFY);
    if (status)
        return status;
    u16 caps = 0;
    for (u16 i = 0; i < SECTOR_BYTES / 2; ++i) {
        if ((i & 63) == 0)
            keyboard_sample();
        u16 word = MMIO16(IDE_DATA);
        if (i == 49)
            caps = word;
        if (i == 60)
            *low = word;
        if (i == 61)
            *high = word;
        if (i == 83 && features)
            *features = word;
    }
    status = ide_wait(ATA_READY | ATA_DRQ, ATA_READY, 1);
    if (status == DN_TIMEOUT && (MMIO8(IDE_STATUS) & (ATA_BUSY | ATA_DRQ)) == ATA_DRQ) {
        /* Older NeonBTL queues a read sector when the IDENTIFY buffer is drained. */
        for (u16 i = 0; i < SECTOR_BYTES / 2; ++i)
            (void)MMIO16(IDE_DATA);
        status = ide_wait(ATA_READY | ATA_DRQ, ATA_READY, 1);
    }
    if (status)
        return status;
    /* A complemented legacy record carries an invalid 28-bit sector count. */
    return (caps & 01000) && (*low || *high) && *high < 010000 ? DN_OK : DN_UNSUPPORTED;
}

u16 ide_sync(void)
{
    u16 status = ide_wait(ATA_READY | ATA_DRQ, ATA_READY, 0);
    if (status)
        return status;
    MMIO16(IDE_HEAD) = ATA_LBA;
    MMIO16(IDE_STATUS) = ATA_FLUSH;
    for (u8 wait = 0; wait < 4; ++wait)
        (void)MMIO8(IDE_STATUS);
    return ide_wait(ATA_READY | ATA_DRQ, ATA_READY, 1);
}

/* LBA 0 is writable only in the exclusive diskette module. */
u16 fd_sector(u8 device, u16 lba, void *data, u8 write)
{
    if (device < FD0_VOLUME || device > FD1_VOLUME || lba >= FD1_SECTORS || (write && !lba && (!disk_active || safe_mode || current_module!=MOD_DISK_MEDIA+1)) || ((u16)data & 1))
        return DN_INVALID;
    if (write) stack_scan();
    u16 result = fd_transfer(device - FD0_VOLUME, lba, data, SECTOR_BYTES, write);
    panel.fd[device - FD0_VOLUME] = !result ? PANEL_READY : result == DN_TIMEOUT ? PANEL_ABSENT : PANEL_FOUND;
    if (!result)
        panel.events |= PANEL_FD_READ;
    return result;
}

u16 ide_write_data(u32 lba, const void *data)
{
    if (lba < DN_IDE_SECTORS || ((u16)data & 1))
        return DN_INVALID;
    stack_scan();
    u16 status = ide_begin(lba, ATA_WRITE);
    if (status)
        return status;
    const u16 *in = data;
    for (u16 i = 0; i < SECTOR_BYTES / 2; ++i) {
        if ((i & 63) == 0)
            keyboard_sample();
        MMIO16(IDE_DATA) = in[i];
    }
    return ide_wait(ATA_READY, ATA_READY, 1);
}
