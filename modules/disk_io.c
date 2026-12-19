#include "disk_app.h"
#include "v2_file.h"
#define WAIT_LIMIT 20000
#define FD_SERVICE() keyboard_sample()
#define FD765_SCAN
#include "fd765.h"

static DiskUI *d;
static u8 dev;
static Block good;
static Block stream[4];
static u16 raw(u16 n)
{
    return dev ? fd_read_lba(dev,n+1,&DB) : ide_read_lba(V2_BASE+n,&DB);
}
static u16 fingerprint(u8 disk,u16 *id,u8 *loader)
{
    u16 value=CRC_START;
    for(u8 i=disk?0:1;i<=3;i++){
        u16 s=disk?fd_read_lba(disk,i,&DB):ide_read_lba(V2_BASE+i-1,&DB);
        if(s)return s;
        if(!i && loader)*loader=!memcmp(DB.bytes+2,"UFD1",4);
        value=crc16(value,&DB,512);
    }
    *id=value;
    return DN_OK;
}
/* Only an advisory meter is incremental. Mutating operations still check
   the current medium and complete metadata before touching the disk. */
static u16 cursor;
static u16 space(void)
{
    VolumeRequest m;
    m.id=cursor;m.offset=d->free;
    u16 rc=volume_on(dev,V2_SPACE_STEP,&m);
    d->valid=!rc;
    d->pending=!rc && m.id<m.count;
    if(!rc){
        cursor=m.id;d->total=m.bytes;d->free=m.offset;d->locked=!m.flags;
    }
    return rc;
}
static u16 probe(void)
{
    static const u8 actions[][6]={
        {D_CHECK,D_PART,D_IMAGE,D_RESTORE,D_REPAIR,D_FORMAT},
        {D_CHECK,D_SURFACE,D_IMAGE,D_COPY,D_BOOT,D_FORMAT},
        {D_CHECK,D_SURFACE,D_IMAGE,D_RESTORE,D_BOOT,D_FORMAT}};
    memcpy(d->choices,actions[dev],6);
    d->boot=d->valid=d->pending=0;cursor=0;
    d->locks=dev?0:44; /* CF images must be taken on an independent device. */
    u16 rc=fingerprint(dev,&d->identity,&d->boot);
    if(dev==1&&d->boot)d->locks|=48;
    if(safe_mode)d->locks|=60;
    if(rc)return rc;
    VolumeRequest m;
    rc=volume_on(dev,V2_MOUNT,&m);
    return rc?rc:space();
}
static u16 guard(u8 initial)
{
    u16 now,rc=fingerprint(dev,&now,0);
    if(rc)return rc;
    if(now!=d->identity)return DN_STALE;
    if(d->action==D_COPY){
        if(dev!=1)return DN_DENIED;
        rc=fingerprint(2,&now,0);
        if(rc)return rc;
        if(initial)d->source_id=now;
        if(now!=d->source_id)return DN_STALE;
    }
    return DN_OK;
}
/* V2_READ looks up both directory records on each call. For a large
   floppy file that seeks back to the directory after every 512 bytes.
   Pin the validated extent only for this file. Recheck it before use,
   and check the selected medium again before reporting a clean scan. */
static u16 check_floppy(VolumeRequest *r,u16 limit)
{
    VolumeRequest q={.id=r->id};
    u16 rc=volume_on(dev,V2_LOCATE,&q);
    if(rc)return rc;
    if(q.kind!=V2_FILE || q.parent!=r->parent || q.serial!=r->serial ||
       q.bytes!=r->bytes || q.crc!=r->crc || !text_equal(q.name,r->name))
        return DN_STALE;
    if(q.bytes && (q.offset>=FD1_SECTORS-1 ||
       q.bytes>((FD1_SECTORS-1-q.offset)<<9)))return DN_FORMAT;
    u16 lba=1+(u16)q.offset, crc=CRC_START;
    u32 left=q.bytes;
    while(left){
        u16 blocks=FD_TRACK-lba%FD_TRACK;
        if(blocks>4)blocks=4;
        u16 n=blocks<<9;
        if(left<n){n=(u16)left;blocks=(n+511)>>9;}
        if(keyboard_poll()==KEY_ESCAPE)return DN_CANCELLED;
        d->sector=lba;
        if((rc=fd_span(dev-FD0_VOLUME,lba,(u8 *)stream,blocks<<9)))return rc;
        crc=crc16(crc,stream,n);
        left-=n;
        lba+=blocks;
        if(!(lba%FD_TRACK)||!left){
            u32 part=(q.bytes-left)*256UL/q.bytes;
            progress(d,(r->id-1)*256UL+part,limit*256UL);
        }
    }
    if(crc!=q.crc){++d->bad;return DN_CRC;}
    ++d->files;
    return DN_OK;
}
static u16 member(VolumeRequest *r,u16 limit)
{
    VolumeRequest q=*r;
    u16 rc=volume_on(dev,V2_FIND,&q);
    if(rc||q.id!=r->id)return rc?rc:DN_FORMAT;
    u16 slots=limit;
    while(q.parent){
        if(!limit--||q.parent==r->id)return DN_FORMAT;
        q.id=q.parent;rc=volume_on(dev,V2_GET,&q);
        if(rc||q.kind!=V2_DIRECTORY)return rc?rc:DN_FORMAT;
    }
    if(r->kind==V2_DIRECTORY){d->dirs++;return DN_OK;}
    if(dev)return check_floppy(r,slots);
    u16 crc=CRC_START;
    r->offset=0;r->buffer=&DB;
    while(r->offset<r->bytes){
        u32 left=r->bytes-r->offset;
        r->count=left>=512?512:left;
        rc=volume_on(dev,V2_READ,r);
        if(rc||!r->count)return rc?rc:DN_IO;
        crc=crc16(crc,&DB,r->count);
        r->offset+=r->count;
        if(keyboard_poll()==KEY_ESCAPE)return DN_CANCELLED;
    }
    if(crc!=r->crc)return DN_CRC;
    d->files++;
    return DN_OK;
}
/* Only a single failed CRC may be repaired. A different, valid generation
   is rollback data and must never be overwritten by this tool. */
static u16 mirror(u16 lba,u16 flags,u8 commit)
{
    u16 length=lba?36:18;
    if(flags==3)return DN_OK;
    u16 from=lba+(flags==2),to=from^1,rc;
    if(!flags){
        rc=raw(lba);
        if(rc)return rc;
        if(crc16(CRC_START,&DB,length)!=DB.words[length/2]){from++;to--;}
    }
    rc=raw(from);
    if(rc)return rc;
    if(crc16(CRC_START,&DB,length)!=DB.words[length/2])return DN_CRC;
    memcpy(&good,&DB,512);
    rc=raw(to);
    if(rc)return rc;
    if(crc16(CRC_START,&DB,length)==DB.words[length/2])return DN_FORMAT;
    if(!commit)return DN_OK;
    if(dev||safe_mode||!disk_active||volume_end(0,V2_ACCESS))return DN_DENIED;
    rc=ide_write_data(V2_BASE+to,&good);
    if(!rc)rc=ide_sync();
    if(!rc)rc=raw(to);
    if(!rc&&memcmp(&good,&DB,512))rc=DN_CRC;
    if(!rc)++d->count;
    return rc;
}
static u16 scan(u8 repair)
{
    VolumeRequest m,r={0};
    u16 rc=volume_on(dev,V2_MOUNT,&m);
    if(!rc)rc=volume_on(dev,V2_INFO,&m);
    if(rc)return rc;
    if(repair&&(!m.flags||dev))return DN_READ_ONLY;
    if(m.kind){
        d->bad++;
        if(repair && (rc=mirror(0,0,0)))return rc;
    }
    while(!(rc=volume_on(dev,V2_SCAN,&r))){
        d->sector=r.id;
        if(r.flags!=3){
            d->bad++;
            if(repair && (rc=mirror(2*r.id,r.flags,0)))return rc;
        }
        if((rc=member(&r,m.count)))return rc;
        if(!(r.id&3))progress(d,r.id,m.count);
    }
    if(rc!=DN_MISSING)return rc;
    if(!repair){
        if(dev && (rc=guard(0)))return rc;
        return d->bad?DN_CRC:DN_OK;
    }
    if((rc=guard(0)))return rc;
    if(m.kind && (rc=mirror(0,0,1)))return rc;
    r.id=0;
    while(!(rc=volume_on(dev,V2_SCAN,&r)))
        if(r.flags!=3 && (rc=mirror(2*r.id,r.flags,1)))return rc;
    return rc==DN_MISSING?DN_OK:rc;
}
u16 module_main(u16 op,void *arg)
{
    d=arg;
    if(!d||!disk_active||d->device>=3)return DN_DENIED;
    dev=d->device;
    if(op==PROBE)return probe();
    if(op==MORE_SPACE&&d->pending)return space();
    if(op==SNAPSHOT)return guard(1);
    if(op==INSPECT)return guard(0);
    if(op!=EXECUTE||d->stage!=WAITING)return DN_DENIED;
    u16 rc=guard(0);
    if(rc)return rc;
    if(d->pending && (d->action==D_APPLY||d->action==D_VOL)){
        VolumeRequest m;
        rc=volume_on(dev,V2_INFO,&m);
        if(rc||!m.flags)return rc?rc:DN_READ_ONLY;
    }
    switch(d->action){
    case D_PLAN:return d->installed?module_call(MOD_DISK_PART,PART_LAYOUT,d):module_call(MOD_DISK_LAYOUT,INSPECT,d);
    case D_APPLY:return module_call(MOD_DISK_PART,PART_CREATE,d);
    case D_VOL:return module_call(MOD_DISK_PART,PART_FORMAT,d);
    case D_CHECK:return scan(0);
    case D_REPAIR:return scan(1);
    default:return dev?module_call(MOD_DISK_MEDIA,EXECUTE,d):DN_DENIED;
    }
}
