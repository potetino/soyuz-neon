#include "abi.h"
#include "learning.h"
#include "v2_file.h"
#include "coach.h"
#include "morph.h"
#include "topics.h"
#define TOTAL (sizeof(checks)/sizeof(*checks))

/* Topic numbers are append-only, one-based in the legacy reserved byte.
   A saved bookmark is data only. It cannot run a command at boot. */
static u16 page_for(const char *key)
{
    u16 hash=crc16(CRC_START,key,text_length(key))+2*(u8)*key;
    u16 lo=0,hi=sizeof(topics)/sizeof(*topics);
    while (lo<hi) {
        u16 i=(lo+hi)>>1;
        if (topics[i].hash<hash) lo=i+1;
        else hi=i;
    }
    return lo<sizeof(topics)/sizeof(*topics) && topics[lo].hash==hash?topics[lo].page:TOTAL;
}

static u16 read_topic(u16 page,const char *key)
{
    if (page>=TOTAL) return DN_MISSING;
    VolumeRequest r={0};
    u16 st=volume_call(V2_MOUNT,&r);
    if (!st) st=v2_named(0,"AI",V2_FIND,&r);
    if (!st) st=v2_named(r.id,"DICT",V2_FIND,&r);
    if (!st) st=v2_named(r.id,"NEON.REF",V2_FIND,&r);
    if (st) return st==DN_MISSING?DN_FORMAT:st;
    if (r.kind!=V2_FILE || r.bytes!=TOTAL*512UL) return DN_FORMAT;
    Block *b=&abi_mailbox.buffer;
    r.offset=(u32)page<<9;
    r.count=512; r.buffer=b;
    st=volume_call(V2_READ,&r);
    if (st) return st;
    if (r.count!=512 || b->bytes[0]!=page || b->bytes[509] ||
        ((u16 *)b)[255]!=checks[page] || crc16(CRC_START,b,510)!=checks[page]) return DN_CRC;
    const char *alias=(const char *)b->bytes+1;
    u8 found=!key;
    while (*alias) {
        const char *start=alias;
        while (*alias && *alias!='|') ++alias;
        if (key && (u16)(alias-start)==text_length(key) && !memcmp(start,key,alias-start)) found=1;
        if (*alias) ++alias;
    }
    if (!found || alias>=(const char *)b->bytes+508) return DN_MISSING;
    guide_topic=page+1;
    if (!key) {
        const char *s=(const char *)b->bytes+1;
        ui_text("Тема: ");
        while (*s && *s!='|') ui_put(*s++);
        ui_put('\n');
    }
    ui_line(alias+1);
    return DN_OK;
}

static u16 bookmark(const Phrase *p)
{
    const char *s=p->words[0];
    if (text_equal(s,"продолжи") || text_equal(s,"напомни") || text_equal(s,"покажи")) {
        if (session.reserved) return read_topic(session.reserved-1,0);
        ui_line("Нет закладки. После статьи введите Сохрани тему.");
        return DN_OK;
    }
    u8 old=session.reserved;
    if (text_equal(s,"сохрани") || text_equal(s,"запомни")) {
        if (!guide_topic) {
            ui_line("Сначала откройте статью. Например: Объясни ОЗУ");
            return DN_OK;
        }
        session.reserved=guide_topic;
    } else if (text_equal(s,"забудь")) session.reserved=0;
    else return DN_UNHANDLED;
    u16 rc=old==session.reserved ? DN_OK : session_save();
    if (rc) session.reserved=old;
    else ui_line(session.reserved?"Тема сохранена. Вернуться: Продолжи тему.":"Закладка удалена.");
    return rc;
}

u16 module_main(u16 op,void *arg)
{
    (void)op;
    const Phrase *p=arg;
    if (text_equal(p->words[0],"разбери")) {
        if (p->count==2 || (p->count==3 && text_equal(p->words[1],"слово")))
            return module_call(MOD_MORPH,MORPH_SHOW,(void *)p->words[p->count-1]);
        ui_line("Пример: Разбери слово задачами");
        return DN_OK;
    }
    if (p->count==2 && text_equal(p->words[1],"тему")) return bookmark(p);
    if (text_equal(p->words[0],"подробнее")) {
        if (p->count!=1) return DN_UNHANDLED;
        if (guide_topic) return read_topic(guide_topic-1,0);
        ui_line("Какую тему открыть? Например: Объясни ОЗУ");
        return DN_OK;
    }
    u8 at=1;
    if (text_equal(p->words[0],"что")) at=2;
    if (text_equal(p->words[0],"расскажи")) {
        if (!text_equal(p->words[1],"про") && !text_equal(p->words[1],"о") &&
            !text_equal(p->words[1],"об")) return DN_UNHANDLED;
        at=2;
    }
    for (u8 normalize=0; normalize<2; ++normalize) {
        char key[LINE_MAX+1]={0};
        u16 used=0;
        for (u8 i=at;i<p->count;++i) {
            const char *s=p->words[i];
            Morph m={.key=s};
            if (normalize && module_call(MOD_MORPH,MORPH_NORMAL,&m)>=256) s=m.normal;
            u8 n=text_length(s);
            if (used+n+(used!=0)>LINE_MAX) return DN_INVALID;
            if (used) key[used++]=' ';
            memcpy(key+used,s,n);
            used+=n;
        }
        u16 st=read_topic(page_for(key),key);
        if (st!=DN_MISSING) return st;
    }
    ui_line("Нет такой статьи. Пример: Объясни банк памяти");
    return DN_OK;
}
