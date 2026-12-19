/* Boot track, raw diskette operations and transactional images. */
#include "disk_app.h"
#include "v2_file.h"
#include "du_boot.h"
#define FD765_POSITION
#define FD_SERVICE() keyboard_sample()
#define FD_SPIN_POLL() do { if (disk_active && graphics_active==DU_PAGE) \
    (void)module_call(MOD_DISK_DRAW,CURSOR_POLL,0); } while (0)
#define WAIT_LIMIT 20000
#include "fd765.h"

static DiskUI *d;
static u8 dev;
static Block verify;
#define SECTORS FD1_SECTORS
#define IMAGE_BYTES (512UL*SECTORS)

static u16 put(u8 destination,u16 lba)
{
    if(safe_mode || !disk_active || destination<1 || destination>2 ||
       (destination==1 && d->boot))return DN_DENIED;
    d->sector=lba;
    u16 rc=fd_sector(destination,lba,&DB,1);
    if(!rc)rc=fd_read_lba(destination,lba,&verify);
    if(!rc && memcmp(&DB,&verify,512))rc=DN_CRC;
    if(!rc)d->count++;
    return rc;
}
static u16 format_fd(void)
{
    u16 serial=d->identity^clock_seconds^0x7139;
    memset(&DB,0,512);
    DB.words[0]=0x4e44;DB.words[1]=0x3246;DB.words[2]=2;
    DB.words[3]=serial?serial:1;DB.words[4]=1;DB.words[5]=64;
    DB.words[7]=SECTORS-1;
    DB.words[9]=crc16(CRC_START,&DB,18);
    u16 rc=put(dev,2);
    if(!rc)rc=put(dev,1);
    if(!rc){memset(&DB,0,512);rc=put(dev,0);}
    if(!rc)rc=volume_end(dev,V2_MOUNT);
    return rc;
}
static u16 source(VolumeRequest *r,u16 i)
{
    if(!r)return fd_read_lba(dev,i,&DB);
    r->offset=(u32)i<<9;r->count=512;r->buffer=&DB;
    u16 rc=volume_call(V2_READ,r);
    if(!rc&&r->count!=512)return DN_FORMAT;
    return rc;
}
static u16 copy(VolumeRequest *image)
{
    u8 destination=image?dev:2;
    u16 crc=CRC_START,rc;
    /* Read every source sector before any destructive write. */
    for(u16 i=0;i<SECTORS;i++){
        d->sector=i;
        if(!(i&15))progress(d,i,2*SECTORS);
        if(keyboard_poll()==KEY_ESCAPE)return DN_CANCELLED;
        if((rc=source(image,i)))return rc;
        crc=crc16(crc,&DB,512);
    }
    if(image && crc!=image->crc)return DN_CRC;
    if((rc=module_call(MOD_DISK_IO,INSPECT,d)))return rc;
    u16 again=CRC_START;
    for(u16 i=0;i<SECTORS;i++){
        if(!(i&15))progress(d,SECTORS+i,2*SECTORS);
        if((rc=source(image,i)))return rc;
        again=crc16(again,&DB,512);
        if(i && (rc=put(destination,i)))return rc;
    }
    if(again!=crc)return DN_CRC;
    if((rc=source(image,0)))return rc;
    return put(destination,0);
}
static u16 image_file(void)
{
    VolumeRequest parent={0},r={.bytes=IMAGE_BYTES,.count=512,.buffer=&DB};
    u16 rc=v2_named(0,"BACKUP",V2_FIND,&parent);
    if(rc)return rc;
    if(parent.kind!=V2_DIRECTORY)return DN_FORMAT;
    const char *name=dev==1?"FD0.DSK":"FD1.DSK";
    if(d->action==D_RESTORE){
        rc=v2_named(parent.id,name,V2_FIND,&r);
        if(rc)return rc;
        if(r.kind!=V2_FILE || r.bytes!=IMAGE_BYTES)return DN_FORMAT;
        return copy(&r);
    }
    rc=v2_named(parent.id,name,V2_BEGIN,&r);
    if(rc)return rc;
    for(u16 i=0;i<SECTORS;i++){
        d->sector=i;
        if(!(i&15))progress(d,i,SECTORS);
        if(keyboard_poll()==KEY_ESCAPE){rc=DN_CANCELLED;break;}
        rc=fd_read_lba(dev,i,&DB);
        if(!rc)rc=volume_call(V2_WRITE,&r);
        if(rc)break;
        d->count++;
    }
    if(!rc)rc=module_call(MOD_DISK_IO,INSPECT,d);
    if(!rc)rc=volume_call(V2_PUBLISH,0);
    if(rc)volume_call(V2_CANCEL,0);
    return rc;
}
static u16 surface(void)
{
    for(u16 i=0;i<SECTORS;i++){
        if(!(i&15))progress(d,i,SECTORS);
        if(keyboard_poll()==KEY_ESCAPE)return DN_CANCELLED;
        u16 rc=fd_read_lba(dev,i,&DB);
        if(rc){
            if(!d->bad)d->sector=i;
            d->bad++;
            if(rc==DN_TIMEOUT||rc==DN_NO_MEDIA)return rc;
        }else d->count++;
    }
    return d->bad?DN_IO:DN_OK;
}
u16 module_main(u16 op,void *arg)
{
    /* The caller's transfer buffer may be in UR6. Only positioning runs
       here. All data and WRITE commands stay behind fd_sector's guards. */
    if(op==FD_POSITION){
        const FdTarget *t=arg;
        if(t->drive>1 || t->side>1 || t->cylinder>=80)return DN_INVALID;
        return fd_position(t);
    }
    d=arg;
    if(!disk_active||op!=EXECUTE||d->stage!=WAITING)return DN_DENIED;
    dev=d->device;
    if(!dev||dev>2)return DN_INVALID;
    if(d->action==D_SURFACE)return surface();
    if(safe_mode)return DN_READ_ONLY;
    switch(d->action){
    case D_BOOT:memcpy(&DB,loader,512);return put(dev,0);
    case D_FORMAT:return format_fd();
    case D_COPY:return dev==1?copy(0):DN_INVALID;
    case D_RESTORE:case D_IMAGE:return image_file();
    default:return DN_UNSUPPORTED;
    }
}
