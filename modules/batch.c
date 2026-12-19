#include "abi.h"
#include "tools_ui.h"
#include "language.h"
#include "coach.h"
#include "v2_file.h"

/* One bounded synchronous transaction. No reference to the browser's
   transfer state: a minimized window can have its own pending operation. */
#define MAX_ITEMS 16
static VolumeRequest list[MAX_ITEMS];
static u16 docs, count;
static u8 device;
static char ext[4],dest[NAME_CAP];

static u16 scan(u8 compare)
{
    VolumeRequest r={0};
    u16 rc=volume_call(V2_MOUNT,&r);
    if (!rc) rc=v2_named(0,"USER",V2_FIND,&r);
    if (!rc) rc=v2_named(r.id,"DOCS",V2_FIND,&r);
    if (rc) return rc;
    if (r.kind!=V2_DIRECTORY || (compare && r.id!=docs)) return DN_STALE;
    docs=r.id;
    rc=v2_named(docs,dest,V2_FIND,&r);
    if (!rc) return DN_EXISTS;
    if (rc!=DN_MISSING) return rc;
    if (device && (rc=volume_on(device,V2_MOUNT,&r))) return rc;
    u16 n=0;
    u32 left=32768UL;
    r.parent=device?0:docs;
    r.id=0;
    while (!(rc=volume_on(device,V2_NEXT,&r))) {
        if (r.kind!=V2_FILE) continue;
        const char *s=r.name;
        while (*s && *s!='.') ++s;
        if (!*s || !text_equal(s+1,ext)) continue;
        if (n==MAX_ITEMS || r.bytes>left) {
            ui_line("Предел группы: 16 файлов и 32 КиБ.");
            return DN_FULL;
        }
        left-=r.bytes;
        VolumeRequest *old=list+n++;
        if (compare) {
            if (n>count || old->id!=r.id || old->serial!=r.serial || old->bytes!=r.bytes ||
                old->crc!=r.crc || !text_equal(old->name,r.name)) return DN_STALE;
        } else *old=r;
    }
    if (rc!=DN_MISSING) return rc;
    if (compare && count!=n) return DN_STALE;
    count=n;
    if (!n) { ui_line("Нет подходящих файлов."); return DN_DONE; }
    rc=volume_call(V2_INFO,&r);
    if (rc) return rc;
    if (!r.flags) return DN_READ_ONLY;
    if (r.parent<=n) return DN_SLOT_LIMIT;
    u32 free=r.offset;
    for (u8 i=0;i<n;i++) {
        u16 need=(list[i].bytes+511)>>9;
        if (need>free) return DN_FULL;
        free-=need;
    }
    return DN_OK;
}

static u16 transfer(u16 parent,const VolumeRequest *source)
{
    VolumeRequest out={.parent=parent,.bytes=source->bytes};
    text_copy(out.name,source->name,NAME_CAP);
    u16 rc=volume_call(V2_BEGIN,&out);
    if (rc) return rc;
    u16 crc=CRC_START;
    for (u32 at=0;at<source->bytes;at+=512) {
        u16 size=source->bytes-at>512?512:source->bytes-at;
        VolumeRequest r={.id=source->id,.offset=at,.count=size,.buffer=&abi_mailbox.buffer};
        rc=volume_on(device,V2_READ,&r);
        if (!rc && (r.count!=size || r.serial!=source->serial)) rc=DN_STALE;
        if (!rc) {
            crc=crc16(crc,r.buffer,size);
            rc=volume_call(V2_WRITE,&r);
        }
        if (rc) break;
        keyboard_sample();
    }
    if (!rc) rc=crc==source->crc?volume_call(V2_PUBLISH,0):DN_CRC;
    if (rc) volume_call(V2_CANCEL,0);
    return rc;
}

static u16 commit(void)
{
    u16 rc=scan(1);
    if (rc) return rc;
    VolumeRequest dir={0};
    char tmp[]="GROUP0";
    do {
        if (!text_equal(tmp,dest)) rc=v2_named(docs,tmp,V2_MKDIR,&dir);
        else rc=DN_EXISTS;
    } while (rc==DN_EXISTS && tmp[5]++<'9');
    if (rc) return rc;
    u16 id=dir.id;
    for (u8 i=0;i<count && !rc;i++) rc=transfer(id,list+i);
    if (!rc) rc=v2_named(docs,dest,V2_RENAME,&dir);
    if (rc) {
        if (v2_discard_tree(id)) { ui_text("Проверьте временную папку "); ui_line(tmp); }
        return rc;
    }
    ui_text("Скопировано: "); ui_number(count); ui_text(" в USER/DOCS/"); ui_line(dest);
    return DN_OK;
}

u16 module_main(u16 op,void *arg)
{
    if (op==PLAN_CLOCK) return commit();
    const char *s=tool_arg(((PhraseInput *)arg)->line,"группа");
    if (!s) return DN_INVALID;
    if (s[0]=='*' && s[1]=='.') s+=2;
    u8 k=0;
    while (*s && *s!=' ' && k<3) ext[k++]=upper(*s++);
    ext[k]=0;
    if (!k || *s!=' ' || !fs_name(ext)) return DN_INVALID;
    while (*s==' ') ++s;
    const char *tail=tool_arg(s,"из документов в");
    device=PRIMARY;
    if (!tail) { tail=tool_arg(s,"с дискеты 0 в"); device=FD0_VOLUME; }
    if (!tail) { tail=tool_arg(s,"с дискеты 1 в"); device=FD1_VOLUME; }
    if (!tail || !(tail=tool_name(tail,dest)) || *tail) return DN_INVALID;
    u16 rc=scan(0);
    if (rc) return rc;
    for (u8 i=0;i<count;i++) {
        ui_text(list[i].name); ui_put(i%3==2?'\n':' ');
    }
    ui_put('\n');
    ui_text("Копировать файлов: "); ui_number(count); ui_text(" в USER/DOCS/"); ui_line(dest);
    ui_line("Введите Да или Нет.");
    return DN_CONFIRM;
}
