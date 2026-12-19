/* Shared by the kernel, disk_media and the relocated DNEX stream loader.
 * See P16HDC.MAC: f.cb0/1 (DD), f.reset, f.spec, f.rw and bcnt. No VPO
 * mailbox or interrupts are available here. Only the 765 ports are used. */
#ifndef DN_FD765_H
#define DN_FD765_H
#define FD_TRACK   10
#define FD_DD_RUN  0062   /* 512 bytes, motor, low density line for 10 sectors */
#define FDC_RQM    0200
#define FDC_DIO    0100
#define FDC_READ   0106
#define FDC_WRITE  0105
#define FD_POSITION 0x765 /* position only, no media data transfer */

typedef struct {
    u8 drive, cylinder, side, retry;
} FdTarget;

#if defined(FD765_IO) || defined(FD765_STREAM)
u8 fd_phase, fd_result[7], fd_unit;
u16 fd_block;
#endif

static u16 fd_ready(u8 direction)
{
    for (u16 left = WAIT_LIMIT; left; --left) {
        if ((left & 127) == 0)
            FD_SERVICE();
        if ((MMIO8(FDC_STATUS) & (FDC_RQM | FDC_DIO)) == (FDC_RQM | direction))
            return DN_OK;
    }
    return DN_TIMEOUT;
}

static u16 fd_command(const u8 *cmd, u8 n, u8 *reply, u8 len)
{
    for (u8 i=0; i<n; i++) {
        if (fd_ready(0)) return DN_TIMEOUT;
        MMIO16(FDC_DATA) = cmd[i];    /* word bus cycle as in VPO wrcmd */
    }
    for (u8 i=0; i<len; i++) {
        /* Only the first result byte may wait for rotational latency. */
        u8 windows = i || len!=7 ? 1 : 6;
        while (fd_ready(FDC_DIO))
            if (!--windows) return DN_TIMEOUT;
        reply[i] = MMIO8(FDC_DATA);
        /* SENSE without an interrupt is a one-byte result, not a PCN. */
        if (!i && reply[0]==0200) break;
    }
    return DN_OK;
}

#if defined(FD765_POSITION) || defined(FD765_STREAM)
static u8 fd_valid, fd_track[2];

static void fd_delay(u16 count)
{
    while (count--) {
#ifdef __pdp11__
        u16 ticks=2048;
        __asm__ volatile ("1: sob %0,1b" : "+r"(ticks) :: "memory");
#endif
        FD_SERVICE();
#ifdef FD_SPIN_POLL
        if (!(count&3)) FD_SPIN_POLL();
#endif
    }
}

/* A 765 accepts a new command while SEEK is still moving. RQM alone
 * is not seek completion. Poll SIS with a gap, draining ready changes.
 * NeonBTL reports PCN=0 and unit 0 even for a successful SEEK on FD1.
 * No overlapping seeks are issued by this driver. */
static u16 fd_move(u8 command, u8 unit, u8 cyl)
{
    u8 move[3]={command,unit,cyl}, sense=010;
    u16 rc=fd_command(move, command==7 ? 2 : 3, 0, 0);
    if (rc) return rc;
    for (u16 n=0; n<512; ++n) {
        fd_delay(1);
        rc=fd_command(&sense,1,fd_result,2);
        if (rc) return rc;
        u8 st=fd_result[0];
        if (st==0200 || (st&0300)==0300) continue;
        if (!(st&040)) continue;
        if (st&010) return DN_NO_MEDIA;
        if (st&0320) return (st&020) ? DN_IO : DN_NO_MEDIA;
        /* Ignore a stale completion for a different track. The original
           NeonBTL model always supplies 20/00 (hex), including on FD1. */
        if ((st!=040 || fd_result[1]) &&
            ((st&3)!=(unit&3) || fd_result[1]!=cyl)) continue;
        fd_delay(2);
        return DN_OK;
    }
    return DN_TIMEOUT;
}

static u16 fd_position(const FdTarget *t)
{
    static const u8 specify[]={3,0301,2}; /* step rate 12, board DMA */
    u8 drive=t->drive, bit=1<<drive;
    u8 select=FD_DD_RUN | (drive<<2) | t->side;
    u16 rc;
    /* Failed requests leave the phase set. Re-initialise before the
       next request, including after a write that must not be replayed. */
    if (fd_phase!=FD_IDLE || t->retry || !fd_valid) {
        fd_valid=0;
        MMIO16(FDC_COUNT)=020;
        MMIO16(FDC_COUNT)=0;          /* never leave RESET asserted */
        fd_delay(1);
    }
    fd_phase=FD_SETUP;
    fd_result[0]=fd_result[1]=fd_result[2]=0;
    MMIO16(FD_SELECT)=select;
    if (!(fd_valid&bit)) {
        rc=fd_command(specify,3,0,0);
        if (rc) return rc;
        fd_delay(110);                /* motor start, once per drive */
        fd_phase=FD_HOME;
        /* A single RECALIBRATE can stop after 77 steps on an 80-cylinder
           drive. Complete the trip before allowing *any* data command. */
        rc=fd_move(7,drive,0);
        if(rc==DN_IO && (fd_result[0]&020))rc=fd_move(7,drive,0);
        if (rc) return rc;
        fd_track[drive]=0;
        fd_valid|=bit;
    }
    if (fd_track[drive]!=t->cylinder) {
        fd_phase=FD_SEEK;
        rc=fd_move(017,(t->side<<2)|drive,t->cylinder);
        if (rc) return rc;
        fd_track[drive]=t->cylinder;
    }
    fd_phase=FD_READING;
    fd_result[0]=fd_result[1]=0;
    return DN_OK;
}
#endif

#if defined(FD765_IO) || defined(FD765_STREAM) || defined(FD765_SCAN)
static u16 fd_transfer(u8 drive, u16 block, u8 *out, u16 bytes, u8 write)
{
    FdTarget t={drive, block/(FD_TRACK*2), (block/FD_TRACK)&1, 0};
    u8 sector=block%FD_TRACK+1, unit=(t.side<<2)|drive;
    /* P16HDC bcnt starts at 4 - N. The terminal count is the end of
       buffer 3. Never cross a side boundary. Writes remain one sector. */
#ifdef FD765_IO
    const u8 count=1;  /* the resident interface always uses a single block */
#else
    u8 count=(bytes+511)>>9;
    if (!bytes || bytes>2048 || (write && bytes!=512) ||
        sector+count>FD_TRACK+1) return DN_INVALID;
#endif
    u8 cmd[]={write?FDC_WRITE:FDC_READ,unit,t.cylinder,t.side,sector,2,
              write?sector:037,5,0377};
    fd_unit=drive;
    fd_block=block;
    u16 rc;
    for (;;) {
#ifdef FD765_STREAM
        rc=fd_position(&t);
#else
        rc=module_call(MOD_DISK_MEDIA,FD_POSITION,&t);
#endif
        if (!rc) {
            MMIO8(FD_SECTORS)=count;
            MMIO8(FDC_COUNT)=4-count;
            if (write) {
                fd_phase=FD_WRITING;
                (void)MMIO16(FD_SELECT);  /* P16HDC: tst hd.sdh, bdir := write */
                for (u16 i=0;i<SECTOR_BYTES;i++) {
                    if (!(i&63)) FD_SERVICE();
                    MMIO8(FD_BUFFER)=out[i];
                }
                MMIO8(FDC_COUNT)=3;
                (void)MMIO16(FD_DIRECTION);
            }
            rc=fd_command(cmd,sizeof(cmd),fd_result,7);
            if (!rc) {
                if (fd_result[0]==0200) rc=DN_IO;
                else if (fd_result[0]&010) rc=DN_NO_MEDIA;
                else if (write && (fd_result[1]&2)) return DN_READ_ONLY;
                else if ((fd_result[0]&0300)||fd_result[1]||fd_result[2]) rc=DN_IO;
                else break;
            }
        }
        /* Never replay a write after an ambiguous completion. */
        if (write || count>1 || t.retry==2 ||
            (rc!=DN_TIMEOUT && rc!=DN_IO && (rc!=DN_NO_MEDIA || !(fd_result[0]&010)))) return rc;
        ++t.retry;
    }
    fd_phase=FD_IDLE;
    if (!write) {
        MMIO8(FDC_COUNT)=4-count;
        (void)MMIO16(FD_DIRECTION);
        u16 length=(u16)count<<9;
        for (u16 i=0;i<length;i++) {
            if (!(i&63)) FD_SERVICE();
            u8 byte=MMIO8(FD_BUFFER);
            if (i<bytes) out[i]=byte;
        }
    }
    return DN_OK;
}

#if !defined(FD765_IO)
/* A failed multi-sector request never publishes data. Localize a bad
   sector with normal, bounded single reads. Caller owns the output area. */
static u16 fd_span(u8 drive,u16 block,u8 *out,u16 bytes)
{
    while (bytes) {
        u16 n=FD_TRACK-block%FD_TRACK;
        if(n>4)n=4;
        n<<=9;
        if(n>bytes)n=bytes;
        u16 rc=fd_transfer(drive,block,out,n,0);
        if(rc && n>512){
            n=512;
            rc=fd_transfer(drive,block,out,n,0);
        }
        if(rc)return rc;
        out+=n;
        bytes-=n;
        block+=n>>9;
    }
    return DN_OK;
}
#endif
#endif
#endif
