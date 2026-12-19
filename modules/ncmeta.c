#include "compiler.h"
#include "v2_file.h"
#include "../sdk/metadata.h"
static u8 header[2048];
static u16 at,end;
#define LINE ((char *)abi_mailbox.buffer.bytes)
u16 module_main(u16 op,void *arg)
{
    Compilation *job=arg;
    if (op==CC_INIT) return meta_init(job->id);
    if (op==CC_LINE) {
        u8 rc=meta_line(LINE);
        if (!rc) rc=preprocess(LINE,0);
        if (rc || !header_name[0]) return rc;
        VolumeRequest item;
        /* v2_named copies the name before switching overlays. The request
           and transfer buffer must remain accessible during the call. */
        if (v2_named(job->folder,header_name,V2_FIND,&item) ||
            item.kind!=V2_FILE || item.bytes>sizeof(header)) return UNKNOWN;
        end=item.bytes;
        u16 crc=CRC_START;
        for (at=0;at<end;at+=512) {
            u16 n=end-at>512 ? 512 : end-at;
            item.offset=at; item.count=n; item.buffer=LINE;
            if (volume_call(V2_READ,&item) || item.count!=n) return UNKNOWN;
            memcpy(header+at,LINE,n);
            crc=crc16(crc,LINE,n);
        }
        if (crc!=item.crc) return UNKNOWN;
        at=0;
        job->more=end; *LINE=0;
        return OK;
    }
    if (op==CC_HEADER) {
        u8 n=0;
        while (at<end) {
            u8 c=header[at++];
            if (c==10 || c==13) break;
            if (!c) return BAD_CHAR;
            if (n==NC_LINE) return LINE_LONG;
            LINE[n++]=c;
        }
        LINE[n]=0; job->more=at<end;
        return preprocess(LINE,1);
    }
    if (op==CC_INFO) { abi_mailbox.length=meta_write(abi_mailbox.buffer.bytes); return OK; }
    return SYNTAX;
}
