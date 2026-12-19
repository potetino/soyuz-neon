/* A handle is private to one DNX task. Read and append work on a verified
   snapshot. The volume writer is reserved only inside close(), never across
   a context switch. A failed write poisons the transaction until close. */
#include "abi.h"
#include "sdk_io.h"
#include "v2_file.h"

#define BUF abi_mailbox.buffer.bytes
#define LIMIT 4096
enum Mode { READING, CREATING, APPENDING };
typedef struct {
    BankRef bank;
    char path[97], leaf[NAME_CAP];
    u16 parent, id, crc, start, position, length, failed;
    u8 mode;
} Handle;

static Handle handles[NATIVE_TASK_LIMIT];

static u16 locate(Handle *f,VolumeRequest *r,u8 recheck)
{
    u16 status=volume_call(V2_MOUNT,0);
    if (!status && f->mode) status=volume_call(V2_ACCESS,r);
    if (!status) status=v2_named(0,"USER",V2_FIND,r);
    if (status) return status;
    const char *p=f->path;
    for (;;) {
        if (r->kind!=V2_DIRECTORY) return DN_INVALID;
        u8 n=0;
        while (*p && *p!='/') {
            if (n==NAME_CAP-1) return DN_NAME_LIMIT;
            f->leaf[n++]=upper((u8)*p++);
        }
        f->leaf[n]=0;
        if (!fs_name(f->leaf)) return DN_INVALID;
        u16 parent=r->id;
        status=v2_named(parent,f->leaf,V2_FIND,r);
        if (!*p) {
            if (recheck && parent!=f->parent) return DN_STALE;
            f->parent=parent;
            if (f->mode==CREATING)
                return status==DN_MISSING ? DN_OK : status ? status : DN_EXISTS;
            if (status) return status;
            if (r->kind!=V2_FILE) return DN_INVALID;
            if (recheck && (r->id!=f->id || r->crc!=f->crc || r->bytes!=f->start))
                return DN_STALE;
            return r->bytes>LIMIT ? DN_FULL : DN_OK;
        }
        if (status) return status;
        ++p;
    }
}
static void discard(Handle *f,u16 owner)
{
    BankRef b=f->bank;
    if (b.serial) bank_release(owner,&b);
    memset(f,0,sizeof(*f));
}
static u16 open_file(Handle *f,SdkCall *req)
{
    u16 *r=req->ctx->r;
    if (f->bank.serial) return DN_BUSY;
    if (r[2]>APPENDING) return DN_INVALID;
    u16 status=sdk_string(req,r[1],(char *)BUF,sizeof(f->path));
    if (status) return status;
    memset(f,0,sizeof(*f));
    text_copy(f->path,(char *)BUF,sizeof(f->path));
    f->mode=r[2];
    VolumeRequest src={0};
    status=locate(f,&src,0);
    if (status) return status;
    BankRef b;
    status=bank_claim(req->owner,1,&b);
    if (status) return status;
    f->bank=b;
    if (f->mode==CREATING) return DN_OK;
    f->id=src.id; f->start=f->length=src.bytes; f->crc=src.crc;
    if (f->mode==APPENDING) f->position=f->length;
    u16 crc=CRC_START;
    for (u16 offset=0;offset<f->length && !status;offset+=512) {
        src.buffer=BUF; src.offset=offset;
        src.count=f->length-offset>512 ? 512 : f->length-offset;
        u16 n=src.count;
        status=volume_call(V2_READ,&src);
        if (!status && src.count!=n) status=DN_STALE;
        if (!status) {
            crc=crc16(crc,BUF,n);
            status=bank_write(req->owner,&b,offset,BUF,n);
        }
        keyboard_sample();
    }
    if (!status && crc!=f->crc) status=DN_CRC;
    if (status) discard(f,req->owner);
    return status;
}
static u16 publish(Handle *f,u16 owner,const BankRef *bank)
{
    if (f->failed) return f->failed;
    if (f->mode==READING || (f->mode==APPENDING && f->start==f->length)) return DN_OK;
    VolumeRequest r={0};
    u16 status=locate(f,&r,1);
    if (status) return status;
    VolumeRequest dest={.bytes=f->length,.buffer=BUF,.flags=f->mode==APPENDING ? V2_REPLACE : 0};
    status=v2_named(f->parent,f->leaf,V2_BEGIN,&dest);
    if (status) return status;
    for (u16 offset=0;offset<f->length && !status;offset+=512) {
        dest.count=f->length-offset>512 ? 512 : f->length-offset;
        status=bank_read(owner,bank,offset,BUF,dest.count);
        if (!status) status=volume_call(V2_WRITE,&dest);
        keyboard_sample();
    }
    if (!status) status=volume_call(V2_PUBLISH,0);
    if (status) volume_call(V2_CANCEL,0);
    return status;
}
u16 module_main(u16 op, void *arg)
{
    SdkCall *req=arg;
    u16 owner=req->owner, index=owner-NATIVE_OWNER_FIRST;
    if (index>=NATIVE_TASK_LIMIT) return DN_DENIED;
    Handle *f=&handles[index];
    if (op==SDK_OPEN) return open_file(f,req);
    BankRef b=f->bank;
    if (!b.serial) return DN_INVALID;
    if (op==SDK_CLOSE || op==SDK_ABORT) {
        u16 status=op==SDK_CLOSE ? publish(f,owner,&b) : DN_OK;
        discard(f,owner);
        return status;
    }
    u16 value=req->ctx->r[1];
    if (op==SDK_SIZE) { req->result=f->length; return DN_OK; }
    if (op==SDK_SEEK) {
        if (f->mode!=READING || value>f->length) return DN_INVALID;
        f->position=value;
        return DN_OK;
    }
    if (op==SDK_GETC) {
        if (f->mode!=READING) return DN_DENIED;
        if (f->position==f->length) { req->result=0xffff; return DN_OK; }
        u16 status=bank_read(owner,&b,f->position,BUF,1);
        if (!status) { req->result=BUF[0]; ++f->position; }
        return status;
    }
    if (f->mode==READING) return DN_DENIED;
    if (f->failed) return f->failed;
    u16 n=1;
    if (op==SDK_PUTC) {
        if (value>255) return f->failed=DN_INVALID;
        BUF[0]=value;
    } else if (op==SDK_PUTS) {
        u16 status=sdk_string(req,value,(char *)BUF,97);
        if (status) return f->failed=status;
        n=text_length((char *)BUF);
    } else return DN_INVALID;
    if (n>LIMIT-f->length) return f->failed=DN_FULL;
    if (n) f->failed=bank_write(owner,&b,f->length,BUF,n);
    if (!f->failed) f->length+=n;
    return f->failed;
}
