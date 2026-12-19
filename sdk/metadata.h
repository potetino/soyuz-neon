#ifndef NEON_META
#define NEON_META
#include "ncc.h"
#include "records.h"
static char meta[6][65], ident[9];
static const char *const tags[]={"ru","en","info","aliases","version","needs"};
static const u8 widths[]={36,36,54,64,12,8};
static u8 meta_init(const char *name)
{
    u8 len=id_size(name);
    ntypes=nobjects=headers=0;
    if (!len) return BAD_ID;
    memcpy(ident,name,len+1);
    memset(meta,0,sizeof(meta));
    return OK;
}
static u8 meta_line(const char *p)
{
    while (*p==' ' || *p=='\t') ++p;
    if (p[0]!='/' || p[1]!='/') return OK;
    p+=2;
    while (*p==' ') ++p;
    if (*p!='@') return OK;
    ++p;
    for (u8 i=0;i<6;++i) {
        const char *s=p,*t=tags[i];
        while (*t && *t==*s) { ++s; ++t; }
        if (*t || *s!=' ') continue;
        while (*s==' ') ++s;
        if (meta[i][0] || !*s) return BAD_META;
        u8 n=0;
        while (*s) {
            if (n==widths[i] || (u8)*s<32 || *s==127) return BAD_META;
            meta[i][n++]=*s++;
        }
        if (i==5 && !same(meta[i],"-") && (!id_size(meta[i]) || same(meta[i],ident))) return BAD_META;
        return OK;
    }
    return BAD_META;
}
static u16 meta_write(u8 *out)
{
    const char *fields[]={"APP1",ident,meta[0],meta[1],ident,meta[2],meta[3],"DNX",meta[4],meta[5]};
    u16 n=0;
    for (u8 i=0;i<10;++i) {
        const char *s=fields[i];
        if (!*s) s=i==8 ? "1.0" : i==9 ? "-" : ident;
        while (*s) out[n++]=*s++;
        if (i==4) { memcpy(out+n,".DNX",4); n+=4; }
        out[n++]='\n';
    }
    return n;
}
#endif
