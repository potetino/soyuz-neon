/* Package transport for local DNEX programs. No launch or script execution
   takes place during inspection, staging or installation. */
#include "compiler.h"
#include "native.h"
#include "v2_file.h"

#define IO abi_mailbox.buffer.bytes

static u16 check_header(u32 size)
{
    NativeHeader h;
    memcpy(&h,IO,sizeof(h));
    if (h.magic[0]!=0x4e44 || h.magic[1]!=0x5845 || h.format!=NATIVE_FORMAT ||
        h.abi!=NATIVE_ABI || h.banks!=1 || h.reserved ||
        (h.rights & ~NATIVE_PUBLIC) ||
        (h.entry & 1) || (h.text & 1) || h.entry>=h.text ||
        (h.stack & 1) || h.stack<NATIVE_STACK_MIN || h.stack>NATIVE_STACK_MAX ||
        (u32)NATIVE_HEADER+h.text+h.data!=size || size+h.bss+h.stack>BANK_BYTES)
        return DN_FORMAT;
    return DN_OK;
}

static u16 transfer(VolumeRequest *file, Compilation *job, u16 parent, u16 flags)
{
    u32 bytes=job ? job->bytes : file->bytes;
    if (bytes<NATIVE_HEADER || bytes>BANK_BYTES || (!job && file->kind!=V2_FILE)) return DN_FORMAT;
    u16 crc=CRC_START, status=DN_OK;
    VolumeRequest dest={.bytes=bytes,.buffer=IO,.flags=flags};
    if (parent) {
        status=v2_named(parent,file->name,V2_BEGIN,&dest);
        if (status) return status;
    }
    for (u16 at=0; at<bytes && !status; at+=SECTOR_BYTES) {
        u16 n=bytes-at>SECTOR_BYTES ? SECTOR_BYTES : (u16)bytes-at;
        if (job) {
            job->offset=at;
            if (module_call(MOD_NCC,CC_READ,job) || abi_mailbox.length!=n)
                status=DN_FORMAT;
        } else {
            file->buffer=IO;
            file->count=n;
            file->offset=at;
            status=volume_call(V2_READ,file);
            if (!status && file->count!=n) status=DN_STALE;
        }
        if (!status && !at) status=check_header(bytes);
        if (status) break;
        crc=crc16(crc,IO,n);
        if (parent) {
            dest.count=n;
            status=volume_call(V2_WRITE,&dest);
        }
        keyboard_sample();
    }
    if (!status && !job && crc!=file->crc) status=DN_CRC;
    if (parent) {
        if (!status) status=volume_call(V2_PUBLISH,0);
        if (status) volume_call(V2_CANCEL,0);
    }
    return status;
}

static u16 stage(Compilation *job,u8 replace)
{
    VolumeRequest root, folder, file, info;
    u16 status=v2_named(0,"DOWNLOAD",V2_FIND,&root);
    if (status) return status;
    if (root.kind!=V2_DIRECTORY) return DN_INVALID;
    status=v2_named(root.id,job->id,V2_FIND,&folder);
    if (!status && (!replace || folder.kind!=V2_DIRECTORY)) return DN_EXISTS;
    if (status && status!=DN_MISSING) return status;
    u8 fresh=status==DN_MISSING;
    char name[NAME_CAP];
    text_copy(name,job->id,sizeof(name));
    text_copy(name+text_length(name),".DNX",5);
    if (!fresh) {
        /* Do not repurpose a download with unknown files or a different ID. */
        status=v2_named(folder.id,"APP.INF",V2_FIND,&info);
        if (!status) status=v2_small(&info,IO,SECTOR_BYTES);
        u8 n=text_length(job->id);
        if (status || info.bytes<6U+n || memcmp(IO,"APP1\n",5) ||
            memcmp(IO+5,job->id,n) || IO[5+n]!='\n') return DN_DENIED;
        status=v2_named(folder.id,name,V2_FIND,&file);
        if (!status) status=transfer(&file,0,0,0);
        if (status) return status;
    }
    status=volume_call(V2_INFO,&info);
    if (status) return status;
    if (info.offset<(u16)((job->bytes+511)/512+1) || (fresh && info.parent<3)) return DN_FULL;
    if (fresh) {
        status=v2_named(root.id,job->id,V2_MKDIR,&folder);
        if (status) return status;
    }
    u16 flags=fresh ? 0 : V2_REPLACE;
    text_copy(file.name,name,sizeof(file.name));
    status=transfer(&file,job,folder.id,flags);
    if (!status) {
        status=module_call(MOD_NCMETA,CC_INFO,job);
        if (!status) status=v2_store(folder.id,"APP.INF",IO,abi_mailbox.length,flags);
    }
    if (status && fresh) v2_discard_tree(folder.id);
    return status;
}

u16 module_main(u16 op,void *arg)
{
    if (op==PKG_CHECK) return transfer(arg,0,0,0);
    if (op==PKG_COPY) {
        PackageCopy *copy=arg;
        return transfer(&copy->source,0,copy->parent,0);
    }
    if (op==PKG_BUILD || op==PKG_REBUILD) return stage(arg,op==PKG_REBUILD);
    return DN_INVALID;
}
