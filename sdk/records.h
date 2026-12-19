#ifndef NCC_RECORDS
#define NCC_RECORDS
/* Lower a small C record to its contiguous word array before code generation.
   This pass resides in the metadata overlay on the guest. */
typedef struct { char tag[9], field[6][9]; u8 count; } Record;
static Record types[4];
static struct { char name[9]; u8 type; } objects[8];
static u8 ntypes,nobjects,headers;
static char header_name[11];
static const char *ws(const char *p)
{
    while (*p==' ' || *p=='\t') ++p;
    return p;
}
static u8 token(const char **p,char *s)
{
    const char *a=ws(*p);
    u8 n=0;
    if (!letter(*a)) return 0;
    while (letter(*a)||digit(*a)) {
        if (n==8) return 0;
        s[n++]=*a++;
    }
    s[n]=0; *p=ws(a);
    return n;
}
static u8 end_line(const char *p)
{
    p=ws(p);
    return !*p || (p[0]=='/' && p[1]=='/');
}
static u8 record_line(char *line,const char *p)
{
    char name[9];
    if (!token(&p,name)) return BAD_ID;
    u8 i=0;
    while (i<ntypes && !same(name,types[i].tag)) ++i;
    if (*p=='{') {
        if (i<ntypes) return DUPLICATE;
        if (i==4) return TOO_DEEP;
        Record *r=&types[ntypes++];
        memcpy(r->tag,name,9);
        r->count=0;
        p=ws(p+1);
        while (*p!='}') {
            if (!token(&p,name) || !same(name,"int")) return SYNTAX;
            if (r->count==6) return TOO_DEEP;
            char *field=r->field[r->count];
            if (!token(&p,field) || *p!=';') return SYNTAX;
            for (u8 j=0;j<r->count;j++) if (same(r->field[j],field)) return DUPLICATE;
            ++r->count; p=ws(p+1);
        }
        p=ws(p+1);
        if (!r->count || *p!=';' || !end_line(p+1)) return SYNTAX;
        *line=0;
    } else {
        if (i==ntypes) return UNKNOWN;
        if (nobjects==8) return TOO_DEEP;
        u8 n=token(&p,name);
        if (!n || *p!=';' || !end_line(p+1)) return SYNTAX;
        for (u8 j=0;j<nobjects;j++) if (same(objects[j].name,name)) return DUPLICATE;
        memcpy(objects[nobjects].name,name,n+1);
        objects[nobjects++].type=i;
        memcpy(line,"int ",4); memcpy(line+4,name,n);
        line+=4+n; *line++='['; *line++='0'+types[i].count;
        memcpy(line,"];",3);
    }
    return OK;
}
static u8 remaining(const char *p) { u8 n=0; while (*p++) ++n; return n; }
static u8 preprocess(char *line,u8 in_header)
{
    char name[9],out[NC_LINE+1];
    const char *p=ws(line),*start=p;
    header_name[0]=0;
    if (end_line(p)) return OK;
    if (*p=='#') {
        ++p;
        if (!token(&p,name) || !same(name,"include")) return OK;
        if (*p!='"') return SYNTAX;
        ++p;
        if (same(p,"neon.h\"")) { *line=0; return OK; }
        if (in_header || headers==4) return TOO_DEEP;
        u8 n=token(&p,name);
        if (!n || !id_size(name) || !same(p,".H\"")) return BAD_ID;
        memcpy(header_name,name,n); memcpy(header_name+n,".H",3);
        ++headers; *line=0;
        return OK;
    }
    if (token(&p,name) && same(name,"struct")) return record_line(line,p);
    p=start;
    u8 pos=0;
    while (!end_line(p)) {
        if (*p=='"') {
            out[pos++]=*p++;
            while (*p) {
                char c=*p++; out[pos++]=c;
                if (c=='"') break;
                if (c=='\\' && *p) out[pos++]=*p++;
            }
        } else if (letter(*p)) {
            const char *q=p;
            while (letter(*p)||digit(*p)) ++p;
            u8 n=p-q;
            if (n<=8) {
                memcpy(name,q,n); name[n]=0;
                if (same(name,"short")) { memcpy(out+pos,"int",3); pos+=3; continue; }
            }
            memcpy(out+pos,q,n); pos+=n;
            if (n<=8 && *ws(p)=='.') {
                u8 i=0;
                while (i<nobjects && !same(name,objects[i].name)) ++i;
                if (i==nobjects) return UNKNOWN;
                Record *r=&types[objects[i].type];
                p=ws(p)+1;
                if (!token(&p,name)) return BAD_ID;
                u8 j=0;
                while (j<r->count && !same(name,r->field[j])) ++j;
                if (j==r->count) return UNKNOWN;
                if (pos+3+remaining(p)>NC_LINE) return LINE_LONG;
                out[pos++]='['; out[pos++]='0'+j; out[pos++]=']';
            }
        } else out[pos++]=*p++;
    }
    out[pos]=0;
    memcpy(line,out,pos+1);
    return OK;
}
#endif
