#include "v2_file.h"
#include "wordbank.h"

/* The only data passed through UR6 are fixed-memory records or stack pointers. */
static u16 fetch_page(WordBank *w, Layer *d, u16 page, Block *block)
{
    u32 offset = (u32)page << 9;
    if (d->loaded && (d->loaded==d->pages || d->hot==page+1)) {
        ++w->hits;
        return bank_read(DICT_OWNER,&d->cache,d->loaded==d->pages ? offset : 0,block,512);
    }
    VolumeRequest r={.id=d->id,.offset=offset,.buffer=block,.count=512};
    u16 status=volume_call(V2_GET,&r);
    if (status==DN_NO_MEDIA && !volume_call(V2_MOUNT,0)) status=volume_call(V2_GET,&r);
    if (status) return status;
    if (r.serial!=d->serial || r.crc!=d->crc || r.bytes!=((u32)d->pages<<9)) return DN_STALE;
    r.offset=offset; r.count=512; r.buffer=block;
    status=volume_call(V2_READ,&r);
    if (status) return status;
    ++w->reads;
    if (r.count!=512 || r.serial!=d->serial) return DN_FORMAT;
    const u16 *head=(void *)block;
    if (head[0]!=0x444e || head[1]!=0x3157 || head[2]!=page || head[3]!=d->pages ||
        head[4]>125 || head[255]!=crc16(CRC_START,block,510)) return DN_CRC;
    if (d->cache.serial) {
        u8 partial = d->loaded && d->loaded!=d->pages;
        status=bank_write(DICT_OWNER,&d->cache,partial ? 0 : offset,block,512);
        if (!status && partial) d->hot=page+1;
    }
    return status;
}

static void dict_free(WordBank *w)
{
    for (u8 i=0;i<2;++i) {
        Layer *d=&w->layers[i];
        if (d->cache.serial) bank_release(DICT_OWNER,&d->cache);
        d->cache.serial=d->loaded=d->hot=0;
    }
}

static u16 dict_boot(WordBank *w)
{
    VolumeRequest r={0};
    u16 status=v2_named(0,"AI",V2_FIND,&r);
    if (!status) status=v2_named(r.id,"DICT",V2_FIND,&r);
    if (status==DN_MISSING) return DN_OK;
    if (status || r.kind!=V2_DIRECTORY) return status ? status : DN_FORMAT;
    u16 parent=r.id;
    for (u8 i=0;i<2;++i) {
        Layer *d=&w->layers[i];
        status=v2_named(parent,i?"EXTRA.DIC":"BASE.DIC",V2_FIND,&r);
        if (status==DN_MISSING) continue;
        if (status) return status;
        if (r.kind!=V2_FILE || !r.bytes || (r.bytes&511) ||
            r.bytes>((u32)(i?499:367)<<9)) return DN_FORMAT;
        d->pages=r.bytes>>9;
        d->id=r.id; d->serial=r.serial; d->crc=r.crc;
        if (ram_banks<256) continue;
        u16 banks=(d->pages+15)>>4;
        if ((i && ram_banks<512) || bank_claim(DICT_OWNER,banks,&d->cache)) {
            if (d->pages>1 && !bank_claim(DICT_OWNER,1,&d->cache)) d->loaded=1;
            continue;
        }
        status=volume_call(V2_LOCATE,&r);
        if (status || r.serial!=d->serial || r.crc!=d->crc || r.parent!=parent ||
            r.bytes!=((u32)d->pages<<9)) return status?status:DN_STALE;
        u16 check=CRC_START;
        for (u16 j=0;j<d->pages;++j) {
            Block *b=&abi_mailbox.buffer;
            status=ide_read_lba(V2_BASE+r.offset+j,b);
            if (status) return status;
            ++w->reads;
            u16 *h=(void *)b;
            if (h[0]!=0x444e || h[1]!=0x3157 || h[2]!=j || h[3]!=d->pages ||
                h[4]>125 || h[255]!=crc16(CRC_START,b,510)) return DN_CRC;
            status=bank_write(DICT_OWNER,&d->cache,(u32)j<<9,b,512);
            if (status) return status;
            /* Advance (old ^ seed) through 510 zero bytes. CRC is linear.
               The validated sector CRC supplies the data term. */
            static const u16 advance[16]={0x6747,0xce8e,0x8d3d,0xa5b,0x14b6,0x296c,0x52d8,0xa5b0,0x5b41,0xb682,0x7d25,0xfa4a,0xe4b5,0xd94b,0xa2b7,0x554f};
            u16 delta=check^CRC_START;
            check=h[255];
            for (u8 bit=0;delta;++bit,delta>>=1)
                if (delta&1) check^=advance[bit];
            check=crc16(check,h+255,2);
            keyboard_sample();
        }
        if (check!=d->crc) return DN_CRC;
        d->loaded=d->pages;
    }
    return DN_OK;
}

static u16 dict_find(WordBank *w)
{
    u8 n=text_length(w->key);
    u16 hash=crc16(CRC_START,w->key,n);
    w->action=0;
    for (u8 i=0;i<2;++i) {
        Layer *d=&w->layers[i];
        if (!d->pages) continue;
        if (i && !d->cache.serial && ram_banks>=256 && bank_available()>12 &&
            !bank_claim(DICT_OWNER,1,&d->cache)) {
            d->loaded=d->pages==1 ? 0 : 1;
        }
        Block b;
        u16 status=fetch_page(w,d,hash%d->pages,&b);
        if (status) return status;
        if (d->cache.serial && d->pages==1) d->loaded=1;
        const u8 *p=b.bytes+10;
        u8 result=0;
        for (u16 j=0;j<((u16 *)&b)[4];++j) {
            if (p>b.bytes+506 || p[0]<2 || p[0]>=WORD_CAP || p+2+p[0]>b.bytes+510 ||
                !p[1] || p[1]>A_VOLUMES) return DN_FORMAT;
            if (p[0]==n && !memcmp(w->key,p+2,n)) {
                if (result) return DN_FORMAT;
                result=p[1];
            }
            p+=2+p[0];
        }
        if (result) { w->action=result; return DN_OK; }
    }
    return DN_OK;
}

static u16 wordbank(u16 op, WordBank *w)
{
    if (op==DICT_BOOT) {
        u16 err=dict_boot(w);
        if (err) {
            dict_free(w);
            memset(w,0,sizeof(*w));
        }
        return err;
    }
    if (op==DICT_FIND) return dict_find(w);
    if (op==DICT_RELEASE) { dict_free(w); return DN_OK; }
    ui_line("Словари 500 КиБ. Основной 200, дополнения 250, резерв 50.");
    for (u8 i=0;i<2;++i) {
        Layer *d=&w->layers[i];
        ui_text(i ? "EXTRA.DIC " : "BASE.DIC ");
        ui_number(d->pages); ui_text(" стр. В ОЗУ ");
        ui_number(d->loaded); ui_put('\n');
    }
    ui_text("Чтений CF "); ui_number(w->reads); ui_text("  Из ОЗУ "); ui_number(w->hits); ui_put('\n');
    return DN_OK;
}
