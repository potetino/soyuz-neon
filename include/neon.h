#ifndef DN_NEON_H
#define DN_NEON_H

/* Addresses and bit masks from the NeonBTL board and the P16 BIOS. */
#define PIC_COMMAND  0161000
#define PIC_MASK     0161002
#define PIT_COUNTER_0 0161010
#define PIT_CONTROL   0161016
#define PIT_MIXER     0161026
#define PPI_A         0161030
#define PPI_C         0161034
#define FDC_DATA     0161072
#define FDC_STATUS   0161070
#define FDC_COUNT    0161076
#define FD_SECTORS  0161044
#define FD_BUFFER    0161040
#define FD_DIRECTION 0161056
#define FD_SELECT    0161054
#define KBD_DATA     0161064
#define KBD_COMMAND  0161066
#define IDE_DATA     0161120
#define IDE_ERROR    0161122
#define IDE_COUNT    0161124
#define IDE_LBA0     0161126
#define IDE_LBA1     0161130
#define IDE_LBA2     0161132
#define IDE_HEAD     0161134
#define IDE_STATUS   0161136
#define UR0          0161220
#define UR2          0161224
#define UR3          0161226
#define UR6          0161234
#define RTC_SEC      0161400
#define RTC_MIN      0161402
#define RTC_HOUR     0161404
#define RTC_A        0161412
#define RTC_B        0161413
#define RTC_DISABLE  0001
#define ROM_RESTART  0174000
#define ROM_PROREG   0174160
#define ROM_GET4K    0174176
#define ROM_GET8K    0174200
#define ROM_FREMEM   0174202
#define ROM_GETSMAP  0174210
#define ROM_MFHLT    0174220
#define ROM_GETRDS   0174230
#define BOOT_MAPBUF  02000
#define ROM_MAP_MAX  128
#define ROM_RESERVE  8
#define ROM_DBUF     0177566

#define ATA_BUSY     0200
#define ATA_READY    0100
#define ATA_FAULT    0040
#define ATA_DRQ      0010
#define ATA_ERR      0001
#define ATA_READ     0040
#define ATA_WRITE    0060
#define ATA_IDENTIFY 0354
#define ATA_FLUSH    0347
#define ATA_LBA      0340

#define WINDOW_STEP  040
#define BANK_BYTES   8192
#define APERTURE     0140000
#define BOOT_WINDOW  040000
#define ENTRY        01000
#define STACK_TOP    APERTURE
/* The linker and diagnostic tools consume the absolute symbols in entry.S. */
#define STACK_FLOOR  0132000
#define STACK_GUARD  0131600
#define STACK_LAST   0131776
#define STACK_RESCUE 0131200
#define STACK_MARK   0125252
#define STACK_WARN   512
#define ARENA_PAGES  11
#define VIDEO_PAGES  5
#define VIDEO_4K_PAGES (2 * VIDEO_PAGES)
#define ARENA_LEX    0300
#define ARENA_LEMMA  0340
#define ARENA_LOG    0400
#define ARENA_WORK   0440
#define ARENA_JOURNAL 0500
#define ARENA_VIDEO_FALLBACK 0540
#define KERNEL_MAX_SECTORS 91
#define KERNEL_LBA   513
#define DN_IDE_SECTORS 1024
#define SECTOR_BYTES 512

#ifndef __ASSEMBLER__
typedef unsigned char u8;
typedef signed char i8;
typedef unsigned int u16;
typedef int i16;
typedef unsigned long u32;

#define MMIO8(address) (*(volatile u8 *)(address))
#define MMIO16(address) (*(volatile u16 *)(address))

extern u16 arena_bank;
extern u16 arena_pages;
extern u16 system_pages;
extern u16 video_bank;
extern u16 rom_map_bytes;
#endif
#endif
