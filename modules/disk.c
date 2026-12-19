/* Exclusive foreground. No command string, plan or macro crosses this boundary. */
#include "disk_app.h"
#include "desk.h"
#include "native.h"
#include "voice.h"
#include "tools_ui.h"
#include "system_tools.h"

static DiskUI *d;
static u8 leave;
static u16 call(u8 id,u8 op) { return module_call(id,op,d); }
static u8 show(u8 mode)
{
    /* Retain the pointer on the visible page while drawing the other.
       An in-place update first restores pixels under the crosshair. */
    u8 covered=mode!=METER || (d->my>=85 && d->my<135);
    if(d->cursor && covered && (d->panel_open || (mode!=FULL && d->stage<=PLAN)))
        call(MOD_DISK_DRAW,CURSOR_OFF);
    d->partial=mode;
    if(d->panel_open && d->stage<=PLAN){
        if(call(MOD_DISK_DRAW,PANEL_HIDE))return 0;
        d->panel_open=0;
    }
    if(d->stage>PLAN && !d->panel_open && call(MOD_DISK_DRAW,PANEL_OPEN))return 0;
    if(mode!=CLOSE_PANEL && call(MOD_DISK_VIEW,PAINT))return 0;
    if(mode==FULL && call(MOD_DISK_DRAW,FLIP))return 0;
    if(d->stage>PLAN && !d->panel_open){
        if(call(MOD_DISK_DRAW,PANEL_SHOW))return 0;
        d->panel_open=1;
    }
    if(d->stage!=WAITING && !d->cursor)call(MOD_DISK_DRAW,CURSOR_ON);
    return 1;
}
static void paint(u8 mode)
{
    if(mode!=NO_CHANGE && !show(mode))leave=2;
}
static void select_drive(u8 device)
{
    d->device=device;d->page=d->stage=HOME;d->focus=3;
    d->err=call(MOD_DISK_IO,PROBE);
    d->changed=FULL;
}
static void back(void)
{
    if(d->stage==HOME){leave=1;return;}
    if(d->stage==PLAN){
        if(d->installed)d->total=d->system_size;
        d->page=HOME;d->next=4;
    }
    d->stage=d->page;d->focus=d->next;
}
static void popup(u8 stage)
{
    if(d->stage<=PLAN)d->next=d->focus;
    d->stage=stage;d->focus=0;
}
static u8 danger(void)
{
    u8 a=d->action;
    return a==D_RESTORE||a==D_FORMAT||a==D_BOOT||a==D_REPAIR||a==D_COPY||a==D_APPLY||a==D_VOL;
}
/* A subsequent PROBE can succeed after a write failure. Save the actual
   failing transaction while its phase, sector and result are still live. */
static void remember_error(void)
{
    d->fail_phase=0;
    if(!d->device || !fd_phase || fd_phase>FD_WRITING ||
       (d->status!=DN_IO && d->status!=DN_NO_MEDIA &&
        d->status!=DN_READ_ONLY && d->status!=DN_TIMEOUT))return;
    d->fail_code=d->status;
    d->fail_sector=fd_block;
    d->fail_unit=fd_unit;
    memcpy(d->fail_st,fd_result,3);
    d->fail_phase=fd_phase;
}
static void run(void)
{
    if(d->action==D_PART){
        if(!d->valid||d->total<8192UL){d->status=DN_FORMAT;popup(RESULT);return;}
        d->system_size=d->total;
        d->page=d->stage=PLAN;d->focus=0;d->selected=0;
        if(call(MOD_DISK_LAYOUT,LAYOUT_INIT))leave=2;
        if(d->installed)d->focus=5;
        return;
    }
    if(d->stage==ASK && danger()){popup(ERASE);return;}
    popup(WAITING);paint(DIALOG);
    if(leave)return;
    d->files=d->dirs=d->bad=d->count=d->sector=0;
    d->status=call(MOD_DISK_IO,EXECUTE);
    remember_error();
    if(d->action==D_APPLY||d->action==D_VOL){d->page=HOME;d->next=4;}
    if(d->page==HOME && (danger()||d->action==D_IMAGE)){
        d->err=call(MOD_DISK_IO,PROBE);
        d->refresh=1;
    }
    while(keyboard_poll()){}
    popup(RESULT);
}
static void enter(u8 f)
{
    if(d->stage>PLAN){
        if(!f || (d->stage!=ASK && d->stage!=ERASE))back();
        else run();
        return;
    }
    if(f==10){back();return;}
    if(f==9){popup(HELP);return;}
    if(d->page==PLAN){
        if(f<=4 && d->installed)return;
        d->focus=f;
        if(f<=4){
            if(!call(MOD_DISK_LAYOUT,LAYOUT_KEY))d->changed=RESIZE;
            return;
        }
        d->action=f==5?D_PLAN:D_APPLY;
        if(d->installed && f==6)d->action=D_VOL;
        if(f==6 && (disk_active!=2 || d->locked || (d->installed&&!d->selected))){popup(BLOCKED);return;}
    }else{
        if(f<3){select_drive(f);return;}
        d->action=d->choices[f-3];d->focus=f;
        if(d->locks&(1<<(f-3))){popup(BLOCKED);return;}
    }
    d->files=d->dirs=d->bad=d->count=d->sector=0;
    d->status=call(MOD_DISK_IO,SNAPSHOT);
    remember_error();
    popup(d->status?RESULT:ASK);
}
static void key(u8 k)
{
    u8 f=d->focus;
    if(k==KEY_ESCAPE||k==KEY_WINDOW_ABORT){back();return;}
    if(k==KEY_ENTER){enter(f);return;}
    if(d->stage>PLAN){
        if(d->stage==ASK||d->stage==ERASE){
            if(k==KEY_TAB)d->focus^=1;
            if(k==KEY_LEFT)d->focus=0;
            if(k==KEY_RIGHT)d->focus=1;
        }
        return;
    }
    if(k==KEY_HELP||k=='?'){popup(HELP);return;}
    if(d->stage==PLAN){
        if(k>='2' && k<='4'){enter(k-'2');return;}
        if(k=='-'||k=='+'){enter(3+(k=='+'));return;}
        if(k==KEY_UP||k==KEY_DOWN){
            d->selected=(d->selected+(k==KEY_UP?d->parts-1:1))%d->parts;return;
        }
        if(k==KEY_LEFT)f=f==9?6:f==(d->installed?5:0)?10:f-1;
        if(k==KEY_TAB||k==KEY_RIGHT)f=f==6?9:f==10?(d->installed?5:0):f+1;
    }else{
        if(k>='1'&&k<='3'){select_drive(k-'1');return;}
        if(k==KEY_LEFT)f=f?f-1:10;
        if(k==KEY_RIGHT||k==KEY_TAB)f=(f+1)%11;
        if(k==KEY_DOWN)f=f<3?3:f<=8?f+2:d->device;
        if(k==KEY_UP)f=f<3?10:f<=4?d->device:f-2;
    }
    d->focus=f;
}
static u8 inside(u16 x,u16 y,u16 w,u16 h)
{
    return d->mx-x<w && d->my-y<h;
}
static void click(void)
{
    if(d->stage>PLAN){
        if(inside(53,193,134,21))enter(0);
        else if((d->stage==ASK||d->stage==ERASE) && inside(196,193,167,21))enter(1);
        return;
    }
    if(inside(293,5,35,21))enter(9);
    else if(inside(333,5,69,21))enter(10);
    else if(d->stage==HOME){
        for(u8 i=0;i<3;i++)if(inside(14+131*i,40,126,37)){enter(i);return;}
        for(u8 i=0;i<6;i++)if(inside(14+197*(i&1),141+39*(i>>1),191,34)){enter(3+i);return;}
    }else{
        for(u8 i=0;i<3;i++)if(inside(15+66*i,120,62,21)){enter(i);return;}
        if(inside(222,120,34,21))enter(3);
        else if(inside(367,120,34,21))enter(4);
        else if(inside(15,232,184,21))enter(5);
        else if(inside(209,232,192,21))enter(6);
        else for(u8 i=0;i<d->parts;i++){
            if(inside(d->edge[i],151,d->edge[i+1]-d->edge[i],26) ||
               inside(15+97*i,180,94,18)){
                d->selected=i;
                return;
            }
        }
    }
}
/* Select the smallest change, preserving the actual focus under a popup. */
static u8 update(u8 stage,u8 page,u8 focus,u8 sel)
{
    d->old=focus;
    if(d->stage>PLAN){
        if(stage<=PLAN)d->prior=focus;
        if(stage!=d->stage)return DIALOG;
        return focus==d->focus?NO_CHANGE:FOCUS;
    }
    if(d->changed==FULL || page!=d->page || d->refresh){
        d->refresh=0;
        return FULL;
    }
    if(stage>PLAN){
        d->old=d->prior;
        return d->prior==d->focus?CLOSE_PANEL:FOCUS;
    }
    if(d->changed==RESIZE)return RESIZE;
    if(sel!=d->selected)return SELECT_VOL;
    return focus!=d->focus?FOCUS:NO_CHANGE;
}
u16 module_main(u16 op,void *arg)
{
    (void)op;(void)arg;
    if(!disk_active||window_active||parked||native_tasks||transfer_active||
       tool_mode||fs_copying()||resource_tests_active()||graphics_active)return DN_BUSY;
    /* A voice phrase can request the UI only. Release the modem before
       drawing the first button. Only physical events reach the modal loop. */
    if(voice_active && (module_call(MOD_VOICE,VOICE_RELEASE,0)||voice_active))return DN_BUSY;
    DiskUI state;
    memset(&state,0,sizeof(state));d=&state;
    u16 rc=bank_claim(DISK_OWNER,8,&d->front);
    if(rc)return rc;
    rc=bank_claim(DISK_OWNER,8,&d->back);
    if(!rc){
        leave=0;d->mx=208;d->my=146;
        if(call(MOD_DISK_DRAW,DRAW_INIT))leave=2;
        if(!leave){select_drive(0);paint(FULL);}
        while(!leave){
            u8 k=keyboard_poll(),press=call(MOD_DISK_DRAW,CURSOR_POLL)&0140;
            if(!press&&!k){
                if(d->pending && d->stage==HOME){
                    d->err=call(MOD_DISK_IO,MORE_SPACE);
                    if(!d->pending)paint(METER);
                }
                continue;
            }
            u8 focus=d->focus,stage=d->stage,page=d->page,sel=d->selected;
            stack_scan();
            d->changed=NO_CHANGE;
            if(k==KEY_OVERRUN){
                if(stage==ASK || stage==ERASE)back();
            }else if(k==KEY_ESCAPE||k==KEY_WINDOW_ABORT)back();
            else if(press&0100){if(stage!=HOME)back();}
            else if(press&040)click();
            else if(k)key(k);
            if(!leave)paint(update(stage,page,focus,sel));
        }
        if(leave==2)rc=DN_IO;
        graphics_restore();console_palette();ui_present();
        bank_release(DISK_OWNER,&d->back);
    }
    bank_release(DISK_OWNER,&d->front);
    return rc;
}
