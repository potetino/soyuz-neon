#ifndef DN_DISK_APP_H
#define DN_DISK_APP_H
#include "volume2.h"
#include "banks.h"
#include "abi.h"
#include "display.h"
#define DISK_OWNER 38
#define DU_PAGE 0xf2
#define DB abi_mailbox.buffer
enum DiskOp { D_CHECK, D_PART, D_IMAGE, D_RESTORE, D_REPAIR, D_FORMAT, D_SURFACE, D_COPY, D_BOOT,
              D_CANCEL, D_APPLY, D_INFO, D_HELP, D_BACK, D_RESCAN, D_PLAN, D_VOL };
enum DiskMode { HOME, PLAN, ASK, ERASE, WAITING, RESULT, HELP, BLOCKED };
enum DrawOp { PAINT, FLIP, CURSOR_ON, CURSOR_OFF, DRAW_RECT, DRAW_TEXT, DRAW_ICON, DRAW_OUTLINE, DRAW_PROGRESS, DRAW_INIT, PANEL_OPEN, PANEL_SHOW, PANEL_HIDE, CURSOR_POLL };
enum Redraw { FULL, FOCUS, DIALOG, RESIZE, SELECT_VOL, METER, CLOSE_PANEL, NO_CHANGE };
enum { PANEL_TOP=68, PANEL_END=233 };
enum MediaOp { PROBE=64, SNAPSHOT, EXECUTE, INSPECT, LAYOUT, LAYOUT_INIT, LAYOUT_KEY, MORE_SPACE };
enum Ink { INK, BG, TILE, TRACK, EDGE, DIM, PALE, WHITE, MINT, SEA, GOLD, ALERT, WINE, BLUE, VIOLET, JADE };
typedef struct {
    BankRef front, back;
    u16 x,y,w,h,mx,my;
    u8 color,icon,cursor,stage,page,focus,device,action,next,down;
    u8 refresh, pending, changed, prior, panel_open;
    u16 edge[5];
    u8 installed,partial,old,choices[6],locks,boot,locked,selected,parts,tab,valid;
    u16 status,err,files,dirs,bad,sector,count,identity,source_id;
    u16 fail_sector;
    u8 fail_phase,fail_unit,fail_st[3],fail_code;
    u32 total,system_size,free,units[4],done,max;
    char text[65],result[42];
} DiskUI;

static inline u16 disk_call(u16 module,u16 op,DiskUI *d)
{
    return module_call(module,op,d);
}
static inline void progress(DiskUI *d,u32 cur,u32 max)
{
    d->done=cur;d->max=max;
    module_call(MOD_DISK_DRAW,DRAW_PROGRESS,d);
}
#endif
