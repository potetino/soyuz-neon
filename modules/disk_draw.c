/* VM4. All pointers passed across a UR6 change live below the aperture. */
#include "disk_app.h"
#include "disk_art.h"
#include "mouse.h"
extern const u8 dn_font[][8],dn_glyph[256];
static const u8 palette[][3]={
 {8,20,32},{16,36,56},{24,52,76},{36,80,106},{71,114,139},{159,189,208},
 {211,230,241},{244,248,255},{104,229,207},{27,128,124},{255,205,112},
 {255,131,110},{85,42,54},{128,186,255},{185,165,255},{22,63,69}};
static DiskUI *d;
/* Two private leases. UR6 holds this code, UR2/UR3 are scratch windows,
   as in splash.c. Never call the resident kernel while remapped. */
static u16 front,back,plane;
static u8 overlay,visible,connected,diagonal,pace;
static u16 line[300],page[300];
static u8 under[7][4];
static u16 px,py;

static inline void map(u16 reg,u16 bank)
{
    __asm__ volatile ("" ::: "memory");
    MMIO16(reg)=bank;
    __asm__ volatile ("" ::: "memory");
}
static void rows(u16 base,u16 top,u16 end)
{
    u16 saved=MMIO16(UR2);
    volatile u16 *out=(volatile u16 *)(BOOT_WINDOW+GRAPHICS_TAO+4*top);
    map(UR2,video_bank+2*WINDOW_STEP);
    for(u16 i=top;i<end;i++){
        u32 address=((u32)(base+page[i])<<6)+((line[i]-BOOT_WINDOW)>>2);
        *out++=address;
        *out++=(address>>16)|(5u<<10)|(14u<<6);
    }
    map(UR2,saved);
}
static u16 init(void)
{
    front=bank_base(DISK_OWNER,&d->front);
    back=bank_base(DISK_OWNER,&d->back);
    if(!front||!back)return DN_INVALID;
    overlay=visible=connected=diagonal=pace=0;
    u16 first=BOOT_WINDOW,step=0;
    for(u16 i=0;i<300;i++){
        line[i]=first;page[i]=step;
        first+=208;
        if(first>BOOT_WINDOW+BANK_BYTES-208){first=BOOT_WINDOW;step+=WINDOW_STEP;}
    }
    return DN_OK;
}
static void flip(void)
{
    u16 prev=front;front=back;back=prev;overlay=0;
    rows(front,0,300);
    if(graphics_active==DU_PAGE)return;
    u16 saved=MMIO16(UR2);
    u32 table=((u32)video_bank<<6)+4096+GRAPHICS_TAO/4;
    volatile u16 *out=(volatile u16 *)(BOOT_WINDOW+GRAPHICS_TAS);
    map(UR2,video_bank+2*WINDOW_STEP);
    for(u16 i=0;i<313;i++){
        u32 p=table+((i>=2&&i<302)?i-2:0);
        *out++=p;*out++=p>>16;
    }
    map(UR2,saved);
    u8 hi[16],lo[16];
    for(u16 i=0;i<16;i++){
        const u8 *c=palette[i];u16 n=raster_color(c[0],c[1],c[2]);
        hi[i]=n>>8;lo[i]=n;
    }
    graphics_write(2,128,hi,16);graphics_write(2,384,lo,16);
    graphics_active=DU_PAGE;
    graphics_table(GRAPHICS_TAS);
}
/* Only the rows crossing the dialogue are redirected. The original
   frame stays intact, so Cancel is just a line table change. */
static inline void transfer(volatile u16 *src,volatile u16 *dst,u16 n)
{
    __asm__ volatile ("1: mov (%0)+,(%1)+\n\t sob %2,1b"
      : "+&r"(src),"+&r"(dst),"+&r"(n) :: "cc","memory");
}
static void margins(void)
{
    u16 saved=MMIO16(UR2),saved3=MMIO16(UR3);
    for(u16 y=PANEL_TOP;y<PANEL_END;y++){
        map(UR2,front+page[y]);map(UR3,back+page[y]);
        volatile u16 *src=(volatile u16 *)line[y];
        volatile u16 *dst=(volatile u16 *)(line[y]+BANK_BYTES);
        if(y>=228)transfer(src,dst,104);
        else{transfer(src,dst,10);transfer(src+94,dst+94,10);}
    }
    map(UR3,saved3);map(UR2,saved);
}
static void rect(u16 x,u16 y,u16 w,u16 h,u16 c)
{
    if(!w||!h||x+w>416||y+h>300)return;
    u16 last=x+w, first=(x+1)>>1, size=(last>>1)-first;
    u16 fill=c*0x1111u, saved=MMIO16(UR2);
    u16 end=y+h;
    for(;y<end;y++){
        map(UR2,plane+page[y]);
        volatile u8 *p=(volatile u8 *)(line[y]+first);
        if(x&1)p[-1]=(p[-1]&15)|(c<<4);
        if(last&1)p[size]=(p[size]&240)|c;
        u16 n=size;
        if(!n)continue;
        if(first&1){*p++=fill;--n;}
        if(n&1)p[n-1]=fill;
        n>>=1;
        /* Bulk fill in words. No call to memset or bank transfer per row. */
        volatile u16 *q=(volatile u16 *)p;
        u16 groups=n>>3;
        if(groups)__asm__ volatile (
            "1: mov %2,(%0)+\n\t mov %2,(%0)+\n\t mov %2,(%0)+\n\t mov %2,(%0)+\n\t"
            "mov %2,(%0)+\n\t mov %2,(%0)+\n\t mov %2,(%0)+\n\t mov %2,(%0)+\n\t"
            "sob %1,1b" : "+&r"(q),"+&r"(groups) : "r"(fill) : "cc","memory");
        for(n&=7;n;n--)*q++=fill;
    }
    map(UR2,saved);
}
/* Every label has a flat background. Expand two pixels at once, taking
   care not to overwrite the neighbour on either side of odd x positions.
   The resident font lives in UR5, outside the temporary mapping. */
static void text(void)
{
    const u8 *glyph[65];
    u16 x=d->x,n=text_length(d->text);
    if(!n || n>64 || x+6*n>416 || d->y>292)return;
    for(u16 i=0;i<n;i++)glyph[i]=dn_font[dn_glyph[(u8)d->text[i]]];
    u16 saved=MMIO16(UR2),ink=d->color,odd=x&1;
    u8 brush[4];
    for(u16 j=0;j<8;j++){
        u16 y=d->y+j;
        map(UR2,plane+page[y]);
        volatile u8 *p=(volatile u8 *)(line[y]+(x>>1));
        u16 first=*p;
        if(!j){
            u16 bg=odd?first>>4:first&15;
            brush[0]=bg*17;brush[1]=(bg<<4)|ink;
            brush[2]=bg|(ink<<4);brush[3]=ink*17;
        }
        u16 carry=0;
        for(u16 i=0;i<n;i++){
            u16 bits=glyph[i][j];
            if(odd){
                bits=(bits<<1)|carry;
                carry=bits>>6;
            }
            *p++=brush[bits&3];*p++=brush[(bits>>2)&3];*p++=brush[(bits>>4)&3];
        }
        if(odd){
            p-=3*n;
            *p=(*p&240)|(first&15);
            p+=3*n;
            *p=(*p&240)|(carry?ink:brush[0]&15);
        }
    }
    map(UR2,saved);
}
static inline void pixel(volatile u8 *p,u16 x,u8 c)
{
    p+=x>>1;
    *p=(x&1)?(*p&15)|(c<<4):(*p&240)|c;
}
static void symbol(void)
{
    u16 saved=MMIO16(UR2);
    const u8 *p=symbols[d->icon];
    for(u16 y=d->y;y<d->y+17u;y++,p+=3){
        map(UR2,plane+page[y]);
        for(u16 i=0;i<17;i++)if(p[i>>3]&(128>>(i&7)))
            pixel((volatile u8 *)line[y],d->x+i,d->color);
    }
    map(UR2,saved);
}
/* Same 7 by 7 sight as the console. The nibble palette is not linear:
   use a contrasting colour per pixel instead of inverting the index.
   Restore both pixels of each saved byte before any damage to the page. */
static const u8 contrast[16]={
    WHITE,WHITE,WHITE,WHITE,WHITE,INK,INK,INK,INK,WHITE,INK,INK,WHITE,INK,INK,WHITE
};
static void cursor(u8 on)
{
    if(d->cursor==on)return;
    if(on){px=d->mx;py=d->my;}
    u16 saved=MMIO16(UR2);
    u16 top=py<3?0:py-3, left=px<3?0:px-3, right=px>412?415:px+3;
    for(u16 y=top;y<=py+3 && y<300;y++){
        u16 bank=overlay&&y>=PANEL_TOP&&y<PANEL_END?back:front;
        map(UR2,bank+page[y]);
        volatile u8 *row=(volatile u8 *)line[y];
        u16 x=y==py?left:px, end=y==py?right:px;
        u8 *saved_pixels=under[y-top];
        for(u16 i=x>>1;i<=end>>1;i++){
            if(on)*saved_pixels++=row[i];
            else row[i]=*saved_pixels++;
        }
        if(on)for(;x<=end;x++){
            u8 n=row[x>>1];
            pixel(row,x,contrast[x&1?n>>4:n&15]);
        }
    }
    map(UR2,saved);
    d->cursor=on;
}
static u16 limit(i16 a,i16 max){return a<0?0:a>max?max:a;}
/* An unplugged MSX mouse also reads FF/FF. Confirm an isolated -1,-1
   packet against the next live sample, but never drift on an open bus. */
static u8 pointer(void)
{
    if(!system_mouse)return 0;
    MousePacket p;
    if(!mouse_read(&p)){
        diagonal=connected;connected=0;d->down=0;
        return 0;
    }
    u8 appeared=!connected;
    connected=1;
    u8 press=p.buttons&~d->down;
    d->down=p.buttons;
    i16 dx=mouse_delta(p.x),dy=mouse_delta(p.y);
    if(diagonal){dx+=mouse_delta(-1);dy+=mouse_delta(-1);diagonal=0;}
    if(d->down & 0100)press&=0100;
    if(dx||dy||press||appeared){
        u16 x=limit(d->mx-dx,415),y=limit(d->my-dy,299);
        if(!d->cursor || x!=d->mx || y!=d->my){
            cursor(0);d->mx=x;d->my=y;visible=1;cursor(1);
        }
    }
    return press;
}
u16 module_main(u16 op,void *arg)
{
    /* While the drive spins up, track motion on the visible page, but do
       not dispatch clicks against controls that are about to change. */
    if(op==CURSOR_POLL && !arg)
        return d && d->stage==HOME && !overlay ? pointer() : 0;
    d=arg;
    if(op==CURSOR_POLL)return pointer();
    /* During offscreen composition keep following movement on the old
       frame. Latch held buttons but never click unseen controls. */
    if(op>=DRAW_RECT && op<=DRAW_OUTLINE && graphics_active==DU_PAGE &&
       !overlay && (!d->partial||d->stage>PLAN) && !(++pace&3))pointer();
    plane=(!d->partial||d->stage>PLAN)?back:front;
    u16 x=d->x,y=d->y,w=d->w,h=d->h,c=d->color;
    switch(op){
    case DRAW_INIT:return init();
    case FLIP:cursor(0);flip();break;
    case PANEL_OPEN:
        if(d->cursor && (px<43||px>=373||py>=225))cursor(0);
        margins();if(visible)cursor(1);break;
    case PANEL_SHOW:cursor(0);rows(back,PANEL_TOP,PANEL_END);overlay=1;break;
    case PANEL_HIDE:
        rows(front,PANEL_TOP,PANEL_END);overlay=0;
        if(visible && d->partial==FULL)cursor(1);
        break;
    case DRAW_TEXT:text();break;
    case DRAW_ICON:symbol();break;
    case DRAW_RECT:rect(x,y,w,h,c);break;
    case DRAW_OUTLINE:
        rect(x,y,w,1,c);rect(x,y+h-1,w,1,c);rect(x,y,1,h,c);rect(x+w-1,y,1,h,c);break;
    case CURSOR_ON:if(visible)cursor(1);break;
    case CURSOR_OFF:cursor(0);break;
    case DRAW_PROGRESS:
        if(d->max && d->done<=d->max){
            u16 width=(u16)((d->done*286UL)/d->max);
            rect(65,175,width,8,MINT);rect(65+width,175,286-width,8,TRACK);
        }
        break;
    default:return DN_INVALID;
    }
    return DN_OK;
}
