/* Banked data and DNFS block streams. No pointers into a DNX bank survive
   a syscall. A writer owns only RAM until an explicit commit. */
#include "abi.h"
#include "desk.h"
#include "dialogue.h"
#include "panel.h"
#include "expansion.h"
#include "system_tools.h"
#include "sdk_io.h"
#include "v2_file.h"
#define BUF abi_mailbox.buffer.bytes
typedef struct {
    BankRef data, spool;
    u16 pages, quota, parent, id, serial, expected, crc, error;
    u32 position, length;
    char path[97], entry[NAME_CAP];
    u8 device, active, kind;
} BankStream;
static BankStream slots[NATIVE_TASK_LIMIT];

static void drop(u16 owner,BankRef *ref)
{
    BankRef b=*ref;
    if (b.serial) bank_release(owner,&b);
    ref->serial=0;
}
static u16 allocate(BankStream *s,u16 owner,u16 pages)
{
    if (!pages) {
        drop(owner,&s->data);
        s->pages=0;
        return DN_OK;
    }
    if (pages>32) return DN_INVALID;
    if (s->pages) return DN_BUSY;
    BankRef b;
    u16 st=bank_claim(owner,pages,&b);
    if (st) return st;
    /* The allocator does not wipe reused banks. */
    memset(BUF,0,512);
    for (u16 i=0;i<pages*16;i++) {
        st=bank_write(owner,&b,(u32)i<<9,BUF,512);
        if (st) { bank_release(owner,&b); return st; }
        keyboard_sample();
    }
    s->data=b; s->pages=pages;
    return DN_OK;
}
static u16 resolve(const char *path,VolumeRequest *r,u8 dev,u8 dir,u8 create)
{
    u16 st=volume_on(dev,V2_MOUNT,r);
    if (st) return st;
    if (create && (st=volume_on(dev,V2_ACCESS,r))) return st;
    r->id=0;
    if (!dev) {
        st=v2_named(0,"USER",V2_FIND,r);
        if (st || r->kind!=V2_DIRECTORY) return st ? st : DN_FORMAT;
    }
    const char *p=path;
    if (dir && !*p) return DN_OK;
    for (;;) {
        u16 n=0;
        while (*p && *p!='/') {
            if (n>=NAME_CAP-1) return DN_NAME_LIMIT;
            r->name[n++]=upper((u8)*p++);
        }
        r->name[n]=0;
        if (!fs_name(r->name)) return DN_INVALID;
        r->parent=r->id;
        st=volume_on(dev,V2_FIND,r);
        if (!*p && create)
            return st==DN_MISSING ? DN_OK : st ? st : DN_EXISTS;
        if (st) return st;
        if (r->kind!=((*p || dir) ? V2_DIRECTORY : V2_FILE)) return DN_INVALID;
        if (!*p) return DN_OK;
        ++p;
    }
}
static u16 begin(BankStream *s,SdkCall *c,u16 op)
{
    u16 *a=c->ctx->r;
    u16 dev=a[2],n=a[3];
    if (dev>2) return DN_INVALID;
    u8 dir=op==SDK_ENTRY;
    if (!dir && s->active) return DN_BUSY;
    if (!dir && n>32) return DN_INVALID;
    VolumeRequest r={0};
    char path[97];
    u16 st=sdk_string(c,a[1],path,sizeof(path));
    if (!st) st=resolve(path,&r,dev,dir,!dir && n);
    if (dir) {
        s->entry[0]=s->kind=0;
        if (st) return st;
        r.parent=r.id; r.id=n;
        st=volume_on(dev,V2_NEXT,&r);
        if (st==DN_MISSING) return DN_OK;
        if (st) return st;
        text_copy(s->entry,r.name,sizeof(s->entry));
        s->kind=r.kind; c->result=r.id;
        return DN_OK;
    }
    if (st) return st;
    if (n) {
        BankRef b;
        st=bank_claim(c->owner,n,&b);
        if (st) return st;
        s->spool=b;
    }
    s->quota=n; s->device=dev; s->parent=r.parent; s->id=r.id;
    s->serial=r.serial; s->expected=r.crc; s->crc=CRC_START;
    s->position=0; s->length=n ? 0 : r.bytes; s->error=0;
    if (n) text_copy(s->path,path,sizeof(s->path));
    s->active=1;
    return DN_OK;
}
static u16 commit(BankStream *s,u16 owner)
{
    u8 d=s->device;
    VolumeRequest r={0};
    u16 st=resolve(s->path,&r,d,0,1);
    if (st || r.serial!=s->serial || r.parent!=s->parent) return st ? st : DN_STALE;
    r.bytes=s->length; r.buffer=BUF; r.flags=0;
    st=volume_on(d,V2_BEGIN,&r);
    if (st) return st;
    BankRef spool=s->spool;
    for (u32 at=0;at<s->length && !st;at+=512) {
        r.count=s->length-at>512 ? 512 : s->length-at;
        st=bank_read(owner,&spool,at,BUF,r.count);
        if (!st) st=volume_on(d,V2_WRITE,&r);
        keyboard_sample();
    }
    if (!st) st=volume_on(d,V2_PUBLISH,&r);
    if (st) volume_end(d,V2_CANCEL);
    return st;
}
static u16 block(BankStream *s,SdkCall *c,u16 op,BankRef *b,u32 off)
{
    u16 *a=c->ctx->r;
    if (op==SDK_PUSH) {
        u16 n=a[3];
        if (!s->quota || !n || n>512 || n>BANK_BYTES-a[2]) return DN_INVALID;
        if (s->length+n>((u32)s->quota<<13)) return DN_FULL;
        BankRef spool=s->spool;
        u16 st=bank_copy(c->owner,&spool,s->length,b,off,n);
        if (!st) { s->length+=n; c->result=n; }
        return st;
    }
    if (s->quota || a[2]>BANK_BYTES-512) return DN_INVALID;
    if (s->position==s->length) return s->crc==s->expected ? DN_OK : DN_CRC;
    VolumeRequest r={.id=s->id,.offset=s->position,.count=512,.buffer=BUF};
    u16 st=volume_on(s->device,V2_READ,&r);
    if (st) return st;
    if (!r.count || r.serial!=s->serial || s->position+r.count>s->length) return DN_STALE;
    s->crc=crc16(s->crc,BUF,r.count);
    s->position+=r.count;
    if (s->position==s->length && s->crc!=s->expected) return DN_CRC;
    c->result=r.count;
    return bank_write(c->owner,b,off,BUF,r.count);
}
static u16 psg_owner;
static u16 port(u16 op,SdkCall *c)
{
    if ((!parked_argon && !(window_active && window_app==MOD_ARGON)) ||
        panel.argon!=PANEL_READY || !argon_detected()) return DN_NO_MEDIA;
    u16 *a=c->ctx->r;
    SdkPort p={.index=op};
    if (op==SDK_MUSIC || op==SDK_SEND) {
        u16 st=sdk_string(c,a[1],p.line,op==SDK_SEND ? sizeof(p.line) : NAME_CAP);
        if (st) return st;
        if (op==SDK_MUSIC) {
            if (psg_owner) return DN_BUSY;
            if (p.line[0] && !fs_name(p.line)) return DN_INVALID;
        } else {
            if (!p.line[0]) return DN_INVALID;
            for (const char *q=p.line;*q;q++) if (*q<32 || *q>126) return DN_INVALID;
        }
    }
    if (op==SDK_PSG && (a[1]>13 || a[2]>255 || !system_sound ||
        (psg_owner && psg_owner!=c->owner))) return DN_DENIED;
    u16 st=module_call(MOD_ARGON,ARGON_SDK,&p);
    if (st) return st;
    if (op==SDK_PSG) {
        psg_owner=c->owner;
        ARGON_PORT(16+a[1])=a[1]==7 ? a[2]&63 : a[2];
    }
    if (op==SDK_RECV) {
        if (a[1]>=sizeof(p.line)) return DN_INVALID;
        c->result=(u8)p.line[a[1]];
    } else c->result=p.result;
    return DN_OK;
}
u16 module_main(u16 op,void *arg)
{
    SdkCall *c=arg;
    u16 owner=c->owner,i=owner-NATIVE_OWNER_FIRST;
    if (i>=NATIVE_TASK_LIMIT) return DN_DENIED;
    BankStream *s=&slots[i];
    if (op>=SDK_MUSIC) return port(op,c);
    if (!op) {
        if (psg_owner==owner) {
            SdkPort p={.index=SDK_PSG};
            if ((parked_argon || (window_active && window_app==MOD_ARGON)) &&
                argon_detected() && !module_call(MOD_ARGON,ARGON_SDK,&p)) {
                ARGON_PORT(24)=0; ARGON_PORT(25)=0; ARGON_PORT(26)=0;
            }
            psg_owner=0;
        }
        drop(owner,&s->spool); drop(owner,&s->data);
        memset(s,0,sizeof(*s)); return DN_OK;
    }
    u16 *a=c->ctx->r;
    if (op==SDK_BANKS) return allocate(s,owner,a[1]);
    if (op==SDK_STREAM || op==SDK_ENTRY) return begin(s,c,op);
    if (op==SDK_NAME) {
        if (a[1]==0xffff) c->result=s->kind;
        else if (a[1]>=NAME_CAP) return DN_INVALID;
        else c->result=a[1]<text_length(s->entry) ? (u8)s->entry[a[1]] : 0;
        return DN_OK;
    }
    if (op==SDK_END) {
        if (!s->active || a[1]>1) return DN_INVALID;
        u16 st=s->error;
        if (!st && a[1] && s->quota) st=commit(s,owner);
        if (!st && a[1] && !s->quota && (s->position!=s->length || s->crc!=s->expected)) st=DN_CRC;
        drop(owner,&s->spool); s->active=0;
        return st;
    }
    BankRef b=s->data;
    u32 off=((u32)a[1]<<13)+a[2];
    u8 invalid=a[1]>=s->pages || a[2]>=BANK_BYTES;
    if (op==SDK_PUSH || op==SDK_PULL) {
        if (!s->active) return DN_INVALID;
        if (!s->error) s->error=invalid ? DN_INVALID : block(s,c,op,&b,off);
        return s->error;
    }
    if (invalid) return DN_INVALID;
    if (op==SDK_PEEK) {
        u16 st=bank_read(owner,&b,off,BUF,1);
        if (!st) c->result=BUF[0];
        return st;
    }
    if (op!=SDK_POKE || a[3]>255) return DN_INVALID;
    BUF[0]=a[3];
    return bank_write(owner,&b,off,BUF,1);
}
