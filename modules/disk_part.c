/* The system prefix and all extents on C keep their physical LBAs.
   A pair of checksummed maps immediately follows the reduced C volume.
   Only the FD0 maintenance boot may shrink C, once, before dialog_init. */
#include "disk_app.h"
typedef struct {
    char magic[4];
    u16 version,serial;
    u32 origin,end;
    u16 count;
    Slice data[3];
    u16 crc;
} Map;
_Static_assert(sizeof(Map)==44 && offsetof(Map,crc)==42,"DUP2 layout");
static Map map;
/* PDP-11 longs put the high word first. The wire format, like DNFS,
   stores both words and bytes little-endian. Only touch 32-bit fields. */
static void wire(Block *p)
{
    for(u8 i=4;i<21;i+=2){
        if(i==8)i++;
        u16 hi=p->words[i];
        p->words[i]=p->words[i+1];p->words[i+1]=hi;
    }
}
static Block b,other,original;
static u32 capacity,tail;
static u16 serial;
static u32 length(void){return b.words[7]+((u32)b.words[8]<<16);}
static u16 read_pair(u32 base)
{
    u16 rc=ide_read_lba(base,&b);
    if(!rc)rc=ide_read_lba(base+1,&other);
    if(rc)return rc;
    if(memcmp(b.bytes,"DNF2",4)||b.words[2]!=2 || !b.words[3] ||
       crc16(CRC_START,&b,18)!=b.words[9] || crc16(CRC_START,&other,18)!=other.words[9])
        return DN_CRC;
    for(u8 i=0;i<9;i++)if(i!=4&&i!=6&&b.words[i]!=other.words[i])return DN_FORMAT;
    if(!b.words[5] || b.words[5]>V2_MAX_SLOTS || b.words[6]>b.words[5] ||
       other.words[6]>b.words[5] || length()<=2+2*b.words[5] || length()>capacity-base)
        return DN_FORMAT;
    return DN_OK;
}
static u16 load(void)
{
    u16 lo,hi,rc=disk_identify(&lo,&hi,0);
    if(rc)return rc;
    capacity=lo+((u32)hi<<16);
    if(capacity<=V2_BASE+2||capacity>V2_MAX_SECTORS)return DN_FORMAT;
    rc=read_pair(V2_BASE);
    if(rc)return rc;
    serial=b.words[3];tail=V2_BASE+length();
    if(tail==capacity)return DN_MISSING;
    if(capacity-tail<2)return DN_FORMAT;
    rc=ide_read_lba(tail,&b);
    if(!rc)rc=ide_read_lba(tail+1,&other);
    if(rc)return rc;
    if(memcmp(&b,&other,sizeof(map))||b.words[21]!=crc16(CRC_START,&b,42))return DN_CRC;
    wire(&b);
    memcpy(&map,&b,sizeof(map));
    if(memcmp(map.magic,"DUP2",4) || map.version!=1 ||
       map.serial!=serial || map.origin!=tail || map.end>capacity || map.count<1 || map.count>3)return DN_FORMAT;
    u32 next=tail+2;
    for(u8 i=0;i<map.count;i++){
        Slice *s=map.data+i;
        if(s->base!=next||s->span<1024||s->span>capacity-next)return DN_FORMAT;
        next+=s->span;
    }
    return next==map.end?DN_OK:DN_FORMAT;
}
static u16 write_block(u32 at)
{
    if(disk_active!=2||safe_mode||at<V2_BASE||at>=capacity)return DN_DENIED;
    u16 rc=ide_write_data(at,&b);
    if(!rc)rc=ide_sync();
    if(!rc)rc=ide_read_lba(at,&other);
    if(!rc && memcmp(&b,&other,512))rc=DN_CRC;
    return rc;
}
static void set_length(u32 n)
{
    b.words[7]=n;b.words[8]=n>>16;
    b.words[9]=crc16(CRC_START,&b,18);
}
static u16 empty(Slice *s,u16 id)
{
    memset(&b,0,sizeof(b));
    memcpy(b.bytes,"DNF2",4);
    b.words[2]=2;b.words[3]=id?id:1;b.words[4]=1;b.words[5]=256;
    set_length(s->span);
    u16 rc=write_block(s->base+1);
    return rc?rc:write_block(s->base);
}
static u16 install(DiskUI *d)
{
    u16 rc=load();
    if(rc!=DN_MISSING || tail!=V2_BASE+d->total || d->parts<2 || d->parts>4)return DN_DENIED;
    if((rc=module_call(MOD_DISK_LAYOUT,INSPECT,d)))return rc;
    if((rc=read_pair(V2_BASE)))return rc;
    u16 used=b.words[6]>other.words[6]?b.words[6]:other.words[6];
    u32 size=d->units[0]<<11;
    if(!d->units[0]||size>=d->total||size<=2+2*b.words[5])return DN_FULL;
    /* Both generations, including tombstones and the older superblock,
       have to be valid and lie entirely inside the proposed C. */
    for(u16 i=2;i<2+2*used;i++){
        if((rc=ide_read_lba(V2_BASE+i,&b)))return rc;
        if(b.words[0]!=0x3245||b.words[1]!=serial||b.words[2]!=i/2||
           b.words[4]>3||crc16(CRC_START,&b,36)!=b.words[18])return DN_CRC;
        u32 start=b.words[6]+((u32)b.words[7]<<16),n=b.words[8]+((u32)b.words[9]<<16);
        if(start>size||(n>>9)+!!(n&511)>size-start)return DN_FULL;
    }
    memset(&map,0,sizeof(map));
    memcpy(map.magic,"DUP2",4);map.version=1;map.serial=serial;
    map.origin=V2_BASE+size;map.end=tail;map.count=d->parts-1;
    u32 next=map.origin+2;
    for(u8 i=0;i<map.count;i++){
        u32 n=(d->units[i+1]<<11)-(i?0:2);
        if(i+1u==map.count)n+=d->total&2047;
        if(n<1024||next>tail||n>tail-next)return DN_INVALID;
        map.data[i]=(Slice){next,n};next+=n;
    }
    if(next!=tail)return DN_INVALID;
    for(u8 i=0;i<map.count;i++){
        rc=empty(&map.data[i],serial+1+i);
        if(rc)return rc;
    }
    memset(&b,0,512);memcpy(&b,&map,sizeof(map));
    wire(&b);b.words[21]=crc16(CRC_START,&b,42);
    if((rc=write_block(map.origin)) || (rc=write_block(map.origin+1)))return rc;
    if((rc=read_pair(V2_BASE)))return rc;
    /* Persist the inactive header first. A torn sector leaves a complete peer. */
    u16 second=other.words[4]-b.words[4];
    if(second==0x8000 || (!second && b.words[6]!=other.words[6]))return DN_FORMAT;
    u8 active=second && second<0x8000;
    if(active)memcpy(&b,&other,512);
    u32 live=V2_BASE+active,spare=V2_BASE+!active;
    memcpy(&original,&b,512);
    set_length(size);
    if((rc=write_block(spare))){memcpy(&b,&original,512);write_block(spare);return rc;}
    if((rc=write_block(live))){
        memcpy(&b,&original,512);
        if(!write_block(live))write_block(spare);
        return rc;
    }
    if((rc=load()))return rc;
    return volume_end(PRIMARY,V2_MOUNT);
}
u16 module_main(u16 op,void *arg)
{
    if(op==PART_COUNT)return load()?3:map.count+3;
    if(op==PART_MOUNT){
        Slice *r=arg;
        u16 rc=load();
        if(rc)return rc;
        if(r->base<3 || r->base>=3+map.count)return DN_MISSING;
        *r=map.data[r->base-3];return DN_OK;
    }
    DiskUI *d=arg;
    if(!d||!disk_active||d->device)return DN_DENIED;
    if(op==PART_LAYOUT){
        u16 rc=load();
        if(rc)return rc;
        d->installed=1;d->parts=map.count+1;d->units[0]=(tail-V2_BASE)>>11;
        for(u8 i=0;i<map.count;i++)d->units[i+1]=(map.data[i].span+(i?0:2))>>11;
        d->total=map.end-V2_BASE;
        return DN_OK;
    }
    if(disk_active!=2||safe_mode||d->stage!=WAITING||volume_end(PRIMARY,V2_ACCESS))return DN_DENIED;
    if(op==PART_CREATE && d->action==D_APPLY && !d->installed)return install(d);
    if(op==PART_FORMAT && d->action==D_VOL && d->installed && d->selected){
        u16 rc=load();
        if(rc)return rc;
        if(d->selected>map.count)return DN_INVALID;
        Slice *s=&map.data[d->selected-1];
        if((rc=read_pair(s->base)))return rc;
        if(length()!=s->span)return DN_FORMAT;
        return empty(s,b.words[3]+1);
    }
    return DN_DENIED;
}
