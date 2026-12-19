/* VM4, 416 packed pixels per line. A short canvas repeats each scanline.
   The video controller reads the four or eight banks directly. */
#include "abi.h"
#include "display.h"
#include "mouse.h"
#include "window.h"
#include "sdk_io.h"

#define WIDTH 416
#define STRIDE (WIDTH/2)
#define ROWS (BANK_BYTES/STRIDE)
#define ROW abi_mailbox.buffer.bytes
/* Keep the front/back banks and widget state while another task draws. */
typedef struct {
    BankRef front_ref, back_ref;
    u16 height, mx, my;
    u8 hi[16],lo[16],menu;
    i16 cursor_color;
    u8 saved[5][5];
    u16 captions[3];
    u8 focus, pushed, opened;
} Frame;
static Frame view, suspended[NATIVE_TASK_LIMIT];
#define pixels view.front_ref
#define back view.back_ref
#define height view.height
#define mx view.mx
#define my view.my
#define hi view.hi
#define lo view.lo
#define menu view.menu
#define cursor_color view.cursor_color
#define saved view.saved
#define captions view.captions
#define focus view.focus
#define pushed view.pushed
#define opened view.opened

extern const u8 dn_font[][8], dn_glyph[256];

static u16 address(u16 y)
{
    return (y/ROWS)*BANK_BYTES + (y%ROWS)*STRIDE;
}
static void show(const BankRef *surface,u8 init)
{
    static const u8 palette[16][3]={
        {0,0,0},{12,18,46},{27,48,85},{36,77,128},
        {36,117,188},{44,194,233},{80,246,218},{191,255,249},
        {71,53,120},{142,84,209},{240,94,175},{255,104,83},
        {255,176,69},{255,230,132},{146,234,104},{255,255,255}};
    if (init) for (u16 i=0;i<16;++i) {
        u16 color=raster_color(palette[i][0],palette[i][1],palette[i][2]);
        hi[i]=color>>8; lo[i]=color;
    }
    u32 base=(u32)bank_base(SURFACE_OWNER,surface)<<6;
    u32 table=((u32)video_bank<<6) + BANK_BYTES/2 + GRAPHICS_TAO/4;
    for (u16 y=0;y<RASTER_ROWS;++y) {
        u32 row=base+(address(height==150 ? y>>1 : y)>>2);
        u16 line[2]={(u16)row,(u16)(row>>16)|(5u<<10)|(14u<<6)};
        graphics_write(2,GRAPHICS_TAO+4*y,line,sizeof(line));
        keyboard_sample();
    }
    if (graphics_active==SDK_DISPLAY) return; /* Page swap preserves palette. */
    for (u16 i=0;i<313;++i) {
        u32 addr=table+((i>=2 && i<302) ? i-2 : 0);
        u16 line[2]={(u16)addr,(u16)(addr>>16)};
        graphics_write(2,GRAPHICS_TAS+4*i,line,sizeof(line));
    }
    u8 colors[16];
    memcpy(colors,hi,16); graphics_write(2,128,colors,16);
    memcpy(colors,lo,16); graphics_write(2,384,colors,16);
    graphics_active=SDK_DISPLAY;
    graphics_table(GRAPHICS_TAS);
}
static void point(u16 x,u8 color)
{
    u8 *p=ROW+(x>>1);
    if (x&1) *p=(*p&15)|(color<<4);
    else *p=(*p&240)|color;
}
static u16 rectangle(const BankRef *s,u16 x,u16 y,u16 w,u16 h,u16 color)
{
    if (color>15 || x>=WIDTH || y>=height || !w || !h || w>WIDTH-x || h>height-y)
        return DN_INVALID;
    u16 end=x+w, first=x>>1, length=((end+1)>>1)-first;
    for (;h;--h,++y) {
        u16 at=address(y)+first, status;
        if ((x|end)&1) {
            status=bank_read(SURFACE_OWNER,s,at,ROW+first,length);
            if (status) return status;
        }
        if (x&1) point(x,color);
        if (end&1) point(end-1,color);
        if (w>1) memset(ROW+((x+1)>>1),color*17,(end>>1)-((x+1)>>1));
        status=bank_write(SURFACE_OWNER,s,at,ROW+first,length);
        if (status) return status;
        keyboard_sample();
    }
    return DN_OK;
}
static u16 line(const BankRef *s,i16 x,i16 y,i16 to_x,i16 to_y,u16 color)
{
    if ((u16)x>=WIDTH || (u16)to_x>=WIDTH || (u16)y>=height || (u16)to_y>=height || color>15)
        return DN_INVALID;
    i16 sx=x<to_x ? 1 : -1, sy=y<to_y ? 1 : -1;
    i16 dx=(to_x-x)*sx, dy=(y-to_y)*sy, error=dx+dy;
    /* Emit one horizontal run per row, including both endpoints. */
    for (;;) {
        i16 start=x;
        while (x!=to_x || y!=to_y) {
            i16 twice=2*error;
            if (twice<=dx) break;
            error+=dy; x+=sx;
        }
        u16 status=rectangle(s,x<start ? x : start,y,1+(x-start)*sx,1,color);
        if (status || (x==to_x && y==to_y)) return status;
        if (2*error>=dy) { error+=dy; x+=sx; }
        error+=dx; y+=sy;
    }
}
static u16 label(const BankRef *s,const SdkCall *call,u16 x,u16 y,u16 color,u16 ptr)
{
    char text[70];
    u16 status=sdk_string(call,ptr,text,sizeof(text));
    if (status) return status;
    u16 n=text_length(text);
    if (color>15 || x>=WIDTH || y>height-8 || n*6>WIDTH-x) return DN_INVALID;
    for (u16 i=0;i<n;++i) if ((u8)text[i]<32) return DN_INVALID;
    for (u16 row=0;row<8;++row) {
        u16 offset=address(y+row);
        status=bank_read(SURFACE_OWNER,s,offset,ROW,STRIDE);
        if (status) return status;
        for (u16 i=0;i<n;++i) {
            u8 glyph=dn_font[dn_glyph[(u8)text[i]]][row];
            for (u16 bit=0;bit<6;++bit)
                if (glyph&(1<<bit)) point(x+i*6+bit,color);
        }
        status=bank_write(SURFACE_OWNER,s,offset,ROW,STRIDE);
        if (status) return status;
    }
    return DN_OK;
}
static u16 limit(i16 n,i16 max)
{
    return n<0 ? 0 : n>=max ? max-1 : n;
}
/* Save the nine pixels of a crosshair plus their paired nibbles. The
   backing store fits in 25 bytes. Leave the display alone while idle. */
static u16 cursor(const BankRef *s,u8 visible)
{
    if (cursor_color<0) return DN_OK;
    u16 left=mx<4 ? 0 : (mx-4)>>1;
    if (left>STRIDE-5) left=STRIDE-5;
    for (i16 dy=-2; dy<=2; ++dy) {
        u16 y=my+dy;
        if (y>=height) continue;
        u16 at=address(y)+left;
        u8 *data=ROW+left;
        if (visible) {
            u16 status=bank_read(SURFACE_OWNER,s,at,data,5);
            if (status) return status;
            memcpy(saved[dy+2],data,5);
            if (dy) point(mx,cursor_color);
            else {
                for (i16 dx=-4;dx<=4;++dx) {
                    u16 x=mx+dx;
                    if (x<WIDTH && (dx < -1 || dx > 1)) point(x,cursor_color);
                }
            }
        } else memcpy(data,saved[dy+2],5);
        u16 status=bank_write(SURFACE_OWNER,s,at,data,5);
        if (status) return status;
    }
    return DN_OK;
}

/* One modal panel per SDK surface. Positions are shared by painting and hit testing. */
static u16 button(const BankRef *s,SdkCall *call,u16 i)
{
    u16 x=30+122*i, y=menu ? 34 : height-42;
    u16 status=rectangle(s,x,y,112,20,focus==i ? 6 : 3);
    if (status) return status;
    return label(s,call,x+8,y+6,focus==i ? 1 : 15,captions[i]);
}
static u16 event(const BankRef *s,SdkCall *call)
{
    if (!opened) return DN_INVALID;
    u16 key=call->ctx->r[1];
    MousePacket p;
    u8 old=focus;
    u8 valid=mouse_read(&p);
    if (!key && (!valid || (!p.x && !p.y && (p.buttons&040)==pushed))) return DN_OK;
    u16 status=cursor(s,0);
    if (status) return status;
    if (valid) {
        mx=limit((i16)mx-mouse_delta(p.x),WIDTH);
        my=limit((i16)my-mouse_delta(p.y),height);
        u8 left=p.buttons & 040;
        u16 top=menu ? 34 : height-42;
        if (left && !pushed && my>=top && my<top+20)
            for (u8 i=0;i<3;i++)
                if (captions[i] && mx>=30u+122*i && mx<142u+122*i) {
                    focus=i; call->result=i+1;
                }
        pushed=left;
    }
    if (key==KEY_ENTER && focus<3) call->result=focus+1;
    if (key==KEY_LEFT || key==KEY_RIGHT || key==KEY_TAB)
        for (u8 i=0;i<3;i++) {
            focus=(focus+(key==KEY_LEFT ? 2 : 1))%3;
            if (captions[focus]) break;
        }
    if (old!=focus) {
        if (old<3 && captions[old]) {
            status=button(s,call,old);
        }
        if (!captions[focus]) focus=3;
        else if (!status) status=button(s,call,focus);
    }
    u16 restored=cursor(s,1);
    return status ? status : restored;
}

static u16 widget(u16 op,SdkCall *call,const BankRef *s)
{
    char buf[57];
    u16 *r=call->ctx->r;
    u16 status=sdk_string(call,op==SDK_WINDOW?r[1]:r[2],buf,op==SDK_WINDOW?57:17);
    if (status) return status;
    if (!*buf) return DN_INVALID;
    for (char *p=buf;*p;p++) if ((u8)*p<32) return DN_INVALID;
    if (op==SDK_MENU || op==SDK_BUTTON) {
        if (!opened || !r[1] || r[1]>3) return DN_INVALID;
        if (focus!=3 && menu!=(op==SDK_MENU)) return DN_INVALID;
        menu=op==SDK_MENU;
        u16 i=r[1]-1;
        captions[i]=r[2];
        if (focus==3) focus=i;
        return button(s,call,i);
    }
    memset(captions,0,sizeof(captions));
    opened=0; focus=3; pushed=0;
    status=rectangle(s,16,10,384,height-20,4);
    if (!status) status=rectangle(s,18,12,380,height-24,1);
    if (!status) status=rectangle(s,18,12,380,20,3);
    if (!status) status=rectangle(s,18,12,4,20,6);
    if (!status) status=label(s,call,30,18,15,r[1]);
    if (!status) { opened=1; cursor_color=15; }
    return status;
}

/* An 8x8 mask. Validate all bytes before touching the first scanline. */
static u16 sprite(const BankRef *s,const SdkCall *call,const u16 *r)
{
    char mask[17];
    if (r[1]>WIDTH-8 || r[2]>height-8 || r[3]>15) return DN_INVALID;
    u16 status=sdk_string(call,r[4],mask,sizeof(mask));
    if (status) return status;
    for (u8 i=0;i<16;i++) {
        u8 c=mask[i];
        if (c>='0' && c<='9') mask[i]=c-'0';
        else if (c>='A' && c<='F') mask[i]=c-'A'+10;
        else return DN_INVALID;
    }
    u16 start=r[1]>>1, bytes=4+(r[1]&1);
    for (u8 y=0;y<8;y++) {
        u16 off=address(r[2]+y)+start;
        status=bank_read(SURFACE_OWNER,s,off,ROW+start,bytes);
        if (status) return status;
        u8 bits=16*mask[2*y]+mask[2*y+1];
        for (u8 x=0;x<8;x++) if (bits&(128>>x)) point(r[1]+x,r[3]);
        status=bank_write(SURFACE_OWNER,s,off,ROW+start,bytes);
        if (status) return status;
    }
    return DN_OK;
}
static u16 page(u16 action,BankRef *front)
{
    BankRef b=back;
    if (action==1) {
        if (opened || cursor_color>=0 || b.serial) return DN_BUSY;
        u16 st=bank_claim(SURFACE_OWNER,height==150 ? 4 : 8,&b);
        if (st) return st;
        st=rectangle(&b,0,0,WIDTH,height,0);
        if (st) bank_release(SURFACE_OWNER,&b);
        else back=b;
        return st;
    }
    if (!b.serial) return DN_INVALID;
    if (action==2) {
        show(&b,0);
        back=*front; pixels=b;
        return DN_OK;
    }
    if (action) return DN_INVALID;
    u16 st=bank_release(SURFACE_OWNER,&b);
    if (!st) back.serial=0;
    return st;
}
static u16 draw(u16 op,SdkCall *call,const BankRef *s)
{
    u16 *r=call->ctx->r;
    switch (op) {
    case SDK_SPRITE: return sprite(s,call,r);
    case SDK_MENU: case SDK_WINDOW: case SDK_BUTTON: return widget(op,call,s);
    case SDK_PALETTE: {
        if (r[1]>15 || r[2]>255 || r[3]>255 || r[4]>255) return DN_INVALID;
        u16 color=raster_color(r[2],r[3],r[4]);
        u8 h=color>>8,l=color;
        hi[r[1]]=h; lo[r[1]]=l;
        graphics_write(2,128+r[1],&h,1);
        graphics_write(2,384+r[1],&l,1);
        return DN_OK;
    }
    case SDK_CLEAR: return rectangle(s,0,0,WIDTH,height,r[1]);
    case SDK_PIXEL: return rectangle(s,r[1],r[2],1,1,r[3]);
    case SDK_LINE: return line(s,r[1],r[2],r[3],r[4],r[5]);
    case SDK_RECT: return rectangle(s,r[1],r[2],r[3],r[4],r[5]);
    case SDK_TEXT: return label(s,call,r[1],r[2],r[3],r[4]);
    case SDK_CURSOR:
        if (r[1]>15 && r[1]!=0xffff) return DN_INVALID;
        cursor_color=r[1];
        return DN_OK;
    default: return DN_UNSUPPORTED;
    }
}

static void help(void)
{
    static const char *const lines[]={
        " СПРАВКА   /   Графика Неон Си 2.0   /   экран и ввод", "",
        " РАССВЕТ    DAWN.C", " ВК                  Вернуться в диалог", "",
        " СВЕТОВОЕ ПЕРО    PAD.C",
        " Движение мыши       Переместить перекрестие",
        " Левая кнопка        Рисовать",
        " Правая кнопка       Стирать",
        " Стрелки             Шаг кисти",
        " Пробел              Очистить поле",
        " ВК                  Завершить и вывести координаты", "",
        " PANEL   стрелки, ВК или щелчок по кнопке",
        " Действия клавиш определяет автор программы.",
        " АР2                 Прервать выполнение программы",
        " Запись без закрытия файла будет отменена.", "",
        " УПР+Х               Открыть эту справку",
        " ВК или АР2          Закрыть справку и продолжить"};
    for (u16 i=0;i<26;++i)
        window_row(i,i<sizeof(lines)/sizeof(lines[0]) ? lines[i] : "",
                   i==0 || i==2 || i==5 || i==13 ? UI_COMMAND : UI_REPLY,-1);
}

u16 module_main(u16 op,void *arg)
{
    if (op==SDK_HELP) { help(); return DN_OK; }
    SdkCall *call=arg;
    if (op==SDK_RESTORE || op==SDK_DISCARD || op==SDK_HIDE) {
        u16 i=call->owner-NATIVE_OWNER_FIRST;
        if (i>=NATIVE_TASK_LIMIT) return DN_INVALID;
        Frame *slot=&suspended[i];
        if (op==SDK_DISCARD) {
            BankRef front=slot->front_ref, other=slot->back_ref;
            memset(slot,0,sizeof(*slot));
            if (other.serial) bank_release(SURFACE_OWNER,&other);
            return bank_release(SURFACE_OWNER,&front);
        }
        if (op==SDK_HIDE) {
            memcpy(slot,&view,sizeof(view));
            memset(&view,0,sizeof(view));
            graphics_restore();
        } else {
            memcpy(&view,slot,sizeof(view));
            memset(slot,0,sizeof(*slot));
            BankRef front=pixels;
            show(&front,0);
        }
        return DN_OK;
    }
    BankRef s=pixels; /* Bank references must survive a remap of UR6. */
    if (!op) {
        graphics_restore();
        if (back.serial) page(0,&s);
        opened=0;
        pixels.serial=0;
        return s.serial ? bank_release(SURFACE_OWNER,&s) : DN_OK;
    }
    u16 *r=call->ctx->r;
    if (op==SDK_SCREEN) {
        if (r[1]>2 || !r[1]) return DN_INVALID;
        if (s.serial || graphics_active) return DN_BUSY;
        height=150*r[1];
        u16 status=bank_claim(SURFACE_OWNER,r[1]*4,&s);
        if (status) return status;
        status=rectangle(&s,0,0,WIDTH,height,0);
        if (status) { bank_release(SURFACE_OWNER,&s); return status; }
        pixels=s;
        cursor_color=-1;
        mx=WIDTH/2; my=height/2;
        MousePacket ignored;
        mouse_read(&ignored);
        show(&s,1);
        return DN_OK;
    }
    if (!s.serial) return DN_DENIED;
    if (op==SDK_BUFFER) return page(r[1],&s);
    if (back.serial) {
        if (op==SDK_MENU || op==SDK_WINDOW || op==SDK_CURSOR || op==SDK_EVENT || op==SDK_BUTTON) return DN_BUSY;
        s=back;
    }
    if (op==SDK_EVENT) return event(&s,call);
    if (op==SDK_MX || op==SDK_MY) {
        call->result=op==SDK_MX ? mx : my;
        return DN_OK;
    }
    if (op==SDK_MOUSE) {
        MousePacket p;
        if (!mouse_read(&p)) return DN_OK;
        call->result=p.buttons>>5;
        u16 nx=limit((i16)mx-mouse_delta(p.x),WIDTH);
        u16 ny=limit((i16)my-mouse_delta(p.y),height);
        if (nx==mx && ny==my) return DN_OK;
        u16 status=cursor(&s,0);
        if (status) return status;
        mx=nx; my=ny;
        return cursor(&s,1);
    }
    u16 status=cursor(&s,0);
    if (status) return status;
    status=draw(op,call,&s);
    u16 restored=cursor(&s,1);
    return status ? status : restored;
}
