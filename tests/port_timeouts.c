/* Compile the guest PIO source with fixed register replies at the MMIO boundary. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>

#define __ASSEMBLER__
#include "neon.h"
#undef __ASSEMBLER__
#include "status.h"

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
#define DN_CORE_H
#include "storage.h"
static u8 disk_active, safe_mode;
static u16 current_module;
static unsigned scans, positions;
static void stack_scan(void) { ++scans; }

static u8 registers[256];
static u16 port_data;
static unsigned accesses, polls;
static u8 *port(u16 address)
{
    assert(address >= 0161000 && address < 0161400);
    ++accesses;
    return &registers[address - 0161000];
}

static void keyboard_sample(void)
{
    ++polls;
}

#define MMIO8(address) (*port(address))
#define MMIO16(address) (port_data)
#include "../drivers/disk.c"
PanelStatus panel;
u16 module_call(u16 id, u16 op, void *args)
{
    assert(id == MOD_DISK_MEDIA && op == FD_POSITION);
    FdTarget *t = args;
    assert(t->drive < 2 && t->cylinder < 80 && t->side < 2);
    ++positions;
    /* Force a failed positioning operation before touching data ports. */
    return DN_TIMEOUT;
}

int main(void)
{
    MMIO8(IDE_STATUS) = ATA_BUSY;
    accesses = polls = 0;
    assert(ide_wait(ATA_DRQ, ATA_DRQ, 1) == DN_TIMEOUT);
    assert(accesses == WAIT_LIMIT && polls != 0);
    MMIO8(IDE_STATUS) = ATA_READY | ATA_ERR;
    assert(ide_wait(ATA_DRQ, ATA_DRQ, 1) == DN_IO);
    MMIO8(IDE_STATUS) = 0;
    assert(ide_wait(ATA_DRQ, ATA_DRQ, 1) == DN_NO_MEDIA);
    MMIO8(IDE_STATUS) = ATA_READY | ATA_DRQ;
    assert(ide_wait(ATA_DRQ, ATA_DRQ, 1) == DN_OK);

    MMIO8(FDC_STATUS) = FDC_RQM;
    accesses = polls = 0;
    assert(fd_ready(FDC_DIO) == DN_TIMEOUT);
    assert(accesses == WAIT_LIMIT && polls != 0);
    assert(fd_ready(0) == DN_OK);

    u16 buf[256];
    assert(fd_sector(FD1_VOLUME, FD1_SECTORS, buf, 0) == DN_INVALID);
    assert(fd_sector(PRIMARY, 0, buf, 0) == DN_INVALID);
    assert(fd_sector(FD0_VOLUME, 0, buf, 1) == DN_INVALID);
    disk_active=1;
    assert(fd_sector(FD0_VOLUME, 0, buf, 1) == DN_INVALID);
    current_module=MOD_DISK_MEDIA+1;
    safe_mode=1;
    assert(fd_sector(FD0_VOLUME, 0, buf, 1) == DN_INVALID);
    assert(!positions && !scans);
    safe_mode=0;
    assert(fd_sector(FD1_VOLUME, 1599, buf, 0) == DN_TIMEOUT);
    assert(positions==3 && !scans);
    assert(fd_sector(FD1_VOLUME, 1599, buf, 1) == DN_TIMEOUT);
    assert(positions==4 && scans==1);
    puts("FD: bounds, boot sector guards, 3 read attempts and no write replay passed.");
    puts("PIO: IDE busy, IDE error, absent IDE, FDC direction and bounded polling passed.");
}
