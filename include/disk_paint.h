#ifndef DN_DISK_PAINT_H
#define DN_DISK_PAINT_H
#include "disk_app.h"
static DiskUI *d;
static inline void draw(u16 op,u16 x,u16 y,u8 c)
{
    d->x=x;d->y=y;d->color=c;
    module_call(MOD_DISK_DRAW,op,d);
}
static inline void box(u16 x,u16 y,u16 w,u16 h,u8 c)
{
    d->w=w;d->h=h;draw(DRAW_RECT,x,y,c);
}
static inline void outline(u16 x,u16 y,u16 w,u16 h,u8 c)
{
    d->w=w;d->h=h;draw(DRAW_OUTLINE,x,y,c);
}
static inline void icon(u16 x,u16 y,u8 id,u8 c)
{
    d->icon=id;draw(DRAW_ICON,x,y,c);
}
static inline void label(u16 x,u16 y,const char *s,u8 c)
{
    text_copy(d->text,s,sizeof(d->text));draw(DRAW_TEXT,x,y,c);
}
static inline void center(u16 x,u16 y,u16 w,const char *s,u8 c)
{
    label(x+(w-text_length(s)*6)/2,y,s,c);
}
static inline void number(u16 right,u16 y,u32 n,u8 c)
{
    char buf[11],*p=buf+10;
    *p=0;
    do { *--p='0'+n%10;n/=10;right-=6; }while(n);
    label(right,y,p,c);
}
static inline void button(u8 id,u16 x,u16 y,u16 w,const char *s,u8 c)
{
    u8 on=d->focus==id;
    box(x,y,w,21,on?c:TILE);center(x,y+7,w,s,on?INK:c);
}
#endif
