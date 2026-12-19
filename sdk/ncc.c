/* Desktop driver for the NEON C compiler. No network or external tools. */
#define NCC_HOST
#define NCC_FRONT
#include "ncc.h"
#include "metadata.h"
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#define MKDIR(name) _mkdir(name)
#else
#define MKDIR(name) mkdir(name,0755)
#endif

static const char *const messages[]={"OK","syntax error","invalid identifier","unknown name",
    "duplicate variable","decimal integer expected (0..32767)","DNX exceeds 7936 bytes",
    "invalid package field","too many variables or nested operations",
    "expected return and closing brace","unsupported asm instruction","line exceeds 96 bytes",
    "unsupported character","unexpected brace or block"};
static void die(const char *what) { perror(what); exit(1); }
static void write_part(const char *path,const u8 *s,u16 n)
{
    FILE *f=fopen(path,"wb");
    if (!f || fwrite(s,1,n,f)!=n || fclose(f)) die(path);
}
static u8 cp866(const u8 **p)
{
    u8 a=*(*p)++;
    if (a<128) return a;
    if ((a!=0xd0 && a!=0xd1) || (**p&0xc0)!=0x80) return 0;
    u16 cp=((a&31)<<6)|(*(*p)++&63);
    if (cp==0x401) return 0xf0;
    if (cp==0x451) return 0xf1;
    if (cp>=0x410 && cp<=0x43f) return (u8)(cp-0x410+128);
    if (cp>=0x440 && cp<=0x44f) return (u8)(cp-0x440+224);
    return 0;
}
static unsigned current_line;
static int translate(const char *path,int raw,int header)
{
    FILE *in=fopen(path,"rb");
    if (!in) die(path);
    u8 source[8196];
    size_t length=fread(source,1,sizeof(source),in);
    if (ferror(in) || fclose(in)) die(path);
    if (length==sizeof(source) || memchr(source,0,length)) {
        fprintf(stderr,"NUL byte or source exceeds 4096 bytes\n"); return 2;
    }
    source[length]=0;
    const u8 *p=source;
    if (!raw && length>=3 && !memcmp(p,"\xef\xbb\xbf",3)) p+=3;
    const u8 *q=p;
    size_t guest_size=0;
    while (*q) {
        if (raw) ++q;
        else if (!cp866(&q)) { fprintf(stderr,"Unsupported UTF-8 character, use ASCII or Cyrillic\n"); return 2; }
        ++guest_size;
    }
    if (guest_size>4096) { fprintf(stderr,"Source exceeds 4096 bytes in CP866\n"); return 2; }
    if (header && guest_size>2048) return LINE_LONG;
    unsigned line=0;
    int status=0;
    while (*p && !status) {
        char text[NC_LINE+1];
        u16 n=0; ++line;
        while (*p && *p!='\n' && *p!='\r') {
            u8 c=raw ? *p++ : cp866(&p);
            if (!c || n>=NC_LINE) { status=c ? LINE_LONG : BAD_CHAR; break; }
            text[n++]=(char)c;
        }
        text[n]=0;
        if (*p=='\r') ++p;
        if (*p=='\n') ++p;
        if (!header && !status) status=meta_line(text);
        if (!status) status=preprocess(text,header);
        if (!status && header_name[0]) {
            char file[1024];
            const char *base=path;
            for (const char *t=path;*t;t++) if (*t=='/' || *t=='\\') base=t+1;
            if (base-path>1000) return BAD_ID;
            memcpy(file,path,base-path);
            strcpy(file+(base-path),header_name);
            status=translate(file,raw,1);
        }
        if (!status) status=compile_line(text);
    }
    if (!header) current_line=line;
    return status;
}
int main(int argc,char **argv)
{
    int raw=argc==4 && same(argv[1],"--866");
    if (argc!=3+raw) {
        fprintf(stderr,"NEON C 2.0 | usage: ncc [--866] NAME.C existing-output-directory\n");
        return 2;
    }
    const char *path=argv[1+raw], *dest=argv[2+raw], *base=path;
    for (const char *p=path;*p;++p) if (*p=='/' || *p=='\\') base=p+1;
    char id[9];
    int i=0;
    while (i<8 && base[i] && base[i]!='.') {
        char c=base[i];
        id[i++]=c>='a' && c<='z' ? c-32 : c;
    }
    id[i]=0;
    if ((!same(base+i,".C") && !same(base+i,".c")) || meta_init(id)) {
        fprintf(stderr,"Use a 1..8 character ASCII ID and .C extension\n"); return 2;
    }
    init_code();
    int status=translate(path,raw,0);
    if (!status) status=finish_code();
    if (status) { fprintf(stderr,"%s:%u: %s\n",path,current_line,messages[status]); return 1; }
    char dir[1024], filename[1060];
    if (!*dest || snprintf(dir,sizeof(dir),"%s/%s",dest,id)>=(int)sizeof(dir)) return 2;
    if (MKDIR(dir)) die(dir); /* No implicit replacement. */
    snprintf(filename,sizeof(filename),"%s/%s.DNX",dir,id);
    write_part(filename,object,used);
    u8 data[512];
    u16 bytes=meta_write(data);
    snprintf(filename,sizeof(filename),"%s/APP.INF",dir);
    write_part(filename,data,bytes);
    printf("%s: %u bytes DNEX, %u bytes APP.INF\n",id,(unsigned)used,(unsigned)bytes);
    return 0;
}
