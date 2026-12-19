/* DNFS v2 personal dictionary. A generation is visible only after its
   complete, verified data page AND the alternate index have been published.
   Slot zero is overlaid on the original STATE pair, never rewritten here. */
#include "abi.h"
#include "book.h"
#include "wordbank.h"
#include "v2_file.h"
#define N 500
#define MASK 128
typedef struct {
    u16 magic, version, generation, changed, used;
    u8 token[N];
    u16 crc;
} Index;
typedef struct {
    u16 magic, version, slot, token, reserved[2];
    Knowledge body;
    u16 crc;
} Page;
_Static_assert(sizeof(Page)==512 && sizeof(Index)==512,"book format");
static Index current, other;
static u16 folder,cached_slot;
static u8 side, ready;
#define buf ((void *)&abi_mailbox.buffer)

static u16 directory(void)
{
    VolumeRequest r={0};
    u16 s=v2_named(0,"AI",V2_FIND,&r);
    if (s==DN_NO_MEDIA && !volume_call(V2_MOUNT,0)) s=v2_named(0,"AI",V2_FIND,&r);
    if (!s) s=v2_named(r.id,"KNOW",V2_FIND,&r);
    if (s) return s;
    if (r.kind!=V2_DIRECTORY) return DN_FORMAT;
    folder=r.id;
    return DN_OK;
}

static u16 io(const char *name,void *data,u8 write)
{
    u16 s;
    VolumeRequest r={0};
    if (write) {
        ((u16 *)data)[255]=crc16(CRC_START,data,510);
        s=v2_named(folder,name,V2_FIND,&r);
        if (!s) {
            /* Never replace an unrelated user file that happens to use
               a reserved name. Check the format and exact page identity. */
            if (r.bytes!=512 || v2_small(&r,buf,512) ||
                memcmp(buf,data,((u16 *)data)[0]==0x504b ? 6 : 4)) return DN_EXISTS;
        } else if (s!=DN_MISSING) return s;
        memcpy(buf,data,512);
        s=v2_store(folder,name,buf,512,V2_REPLACE);
        if (s) return s;
    }
    s=v2_named(folder,name,V2_FIND,&r);
    if (s) return s;
    if (r.bytes!=512) return DN_FORMAT;
    s=v2_small(&r,buf,512);
    if (s) return s;
    if (r.count!=512 || ((u16 *)buf)[255]!=crc16(CRC_START,buf,510)) return DN_CRC;
    if (write && memcmp(data,buf,512)) return DN_STALE;
    memcpy(data,buf,512);
    return DN_OK;
}

static u16 index_io(Index *idx,u8 which,u8 write)
{
    u16 s=io(which?"BOOKB.KIX":"BOOKA.KIX",idx,write);
    if (s) return s;
    if (idx->magic!=0x494b || idx->version!=1 || idx->changed>=N) return DN_FORMAT;
    u16 count=1;
    for (u16 i=1;i<N;i++) if (idx->token[i]) {
        if (!(idx->token[i]&127)) return DN_FORMAT;
        ++count;
    }
    return count==idx->used ? DN_OK : DN_FORMAT;
}

/* This scratch sector lives in this module. Only buf crosses UR6. */
static Page page;
static u16 page_io(Index *idx,u16 slot,Knowledge *k,u8 write)
{
    u16 t=idx->token[slot]&127;
    if (!t) return DN_MISSING;
    char name[]="P000A.KDB";
    name[1]+=slot/100; name[2]+=slot/10%10; name[3]+=slot%10;
    name[4]+=t&1;
    if (write) {
        page.magic=0x504b; page.version=1; page.slot=slot; page.token=t;
        page.body=*k;
    }
    u16 s=io(name,&page,write);
    if (s) return s;
    if (page.magic!=0x504b || page.version!=1 || page.slot!=slot || page.token!=t ||
        (slot && page.body.driver.id[0])) return DN_FORMAT;
    if (write) return DN_OK;
    *k=page.body;
    if (idx->token[slot]&MASK) {
        memset(k->aliases,0,sizeof(k->aliases));
        memset(k->skills,0,sizeof(k->skills));
    }
    LearningRequest req={.current=k};
    return module_call(MOD_LEARNING,LEARN_VALIDATE,&req);
}

/* Validated, read-only pages in this module's unused UR6 space.
   Never expose a module pointer to another bank. Slot zero is the
   resident base page, so zero is also the invalid tag. */
#define CACHE_PAGES 4
static Knowledge hot[CACHE_PAGES];
static u16 tags[CACHE_PAGES], hand;

static void invalidate(void)
{
    cached_slot=hand=0;
    memset(tags,0,sizeof(tags));
}

static u16 fetch(Book *b,u16 which)
{
    if (cached_slot==which) return DN_OK;
    for (u16 i=0;i<CACHE_PAGES;i++) {
        if (tags[i]==which) {
            b->page=hot[i];
            cached_slot=which;
            return DN_OK;
        }
    }
    cached_slot=0;
    u16 status=page_io(&current,which,&b->page,0);
    if (!status) {
        hot[hand]=b->page;
        tags[hand]=cached_slot=which;
        hand=(hand+1)%CACHE_PAGES;
    }
    return status;
}

static u16 restore(Index *idx,Book *b,Knowledge *target)
{
    cached_slot=0;
    u16 s;
    if (idx->changed && idx->token[idx->changed]) {
        s=page_io(idx,idx->changed,&b->page,0);
        if (s) return s;
    }
    if (idx->token[0]) return page_io(idx,0,target,0);
    s=store_load(b->legacy,target,sizeof(*target));
    if (s==DN_MISSING) {
        memset(target,0,sizeof(*target)); target->version=2;
        return DN_OK;
    }
    if (s) return s;
    LearningRequest req={.current=target};
    return module_call(MOD_LEARNING,LEARN_VALIDATE,&req);
}

static void select_index(Book *b)
{
    invalidate(); ready=1; b->live=1; b->pages=current.used; b->generation=current.generation;
    b->slot=0;
}

static u16 mount(Book *b)
{
    invalidate();
    u16 s=directory();
    if (s) return s;
    u16 a=index_io(&current,0,0), d=index_io(&other,1,0);
    if (a==DN_MISSING && d==DN_MISSING && !b->live) {
        memset(&current,0,sizeof(current));
        current.magic=0x494b; current.version=1; current.used=1;
        side=0; ready=1; b->pages=1;
        return DN_OK;
    }
    if (a && d) return DN_CRC;
    side=!d && (a || (short)(other.generation-current.generation)>0);
    Index *idx=side?&other:&current;
    s=restore(idx,b,b->base);
    if (s && !a && !d) {
        side^=1; idx=side?&other:&current;
        s=restore(idx,b,b->base);
    }
    if (s) return s==DN_MISSING?DN_CRC:s;
    if (side) current=other;
    select_index(b);
    return DN_OK;
}

enum { ROOM=1, MATCH=2 };
static u8 scan(Knowledge *k,const char *key,u8 type)
{
    u8 result=0;
    if (type==S_FACT) {
        for (u8 i=0;i<FACTS;i++) {
            if (!k->facts[i].key[0]) result=ROOM;
            else if (text_equal(k->facts[i].key,key)) return MATCH;
        }
        return result;
    }
    for (u8 i=0;i<ALIASES;i++) {
        if (text_equal(k->aliases[i].word,key)) return MATCH;
        if (!k->aliases[i].word[0] && type==S_SYN) result=ROOM;
    }
    for (u8 i=0;i<SKILLS;i++) {
        if (text_equal(k->skills[i].name,key)) return MATCH;
        if (!k->skills[i].name[0] && type==S_SKILL) result=ROOM;
    }
    if (text_equal(k->driver.word,key)) return MATCH;
    return result;
}

static u16 route(Book *b)
{
    const Phrase *p=b->phrase;
    if (p->count==2 && p->tags[0]==A_KNOW) {
        u16 number=0;
        for (const char *c=p->words[1];*c;c++) {
            if (*c<'0'||*c>'9'||number>50) return DN_INVALID;
            number=number*10+*c-'0';
        }
        if (number==1) return DN_OK;
        for (u16 slot=1;slot<N;slot++)
            if (current.token[slot] && --number==1) {
                b->slot=slot;
                return fetch(b,slot);
            }
        return DN_MISSING;
    }
    u8 type=p->count==1?0:p->tags[1];
    const char *key=p->words[type?2:0];
    u8 primary=scan(b->base,key,type);
    if (primary==MATCH || (primary && !b->live)) return DN_OK;
    u16 i=1+crc16(CRC_START,key,text_length(key))%(N-1),free=0;
    for (u16 j=1;j<N;j++) {
        if (!current.token[i]) {
            if (!free) free=i;
            break;
        }
        u16 s=fetch(b,i);
        if (s) return s;
        u8 found=scan(&b->page,key,type);
        if (found==MATCH) { b->slot=i; return DN_OK; }
        if (found && !free) free=i;
        if (++i==N) i=1;
    }
    if (primary || !type) return DN_OK;
    if (!free || (!current.token[free] && current.used+dictionary.layers[1].pages>=N)) return DN_FULL;
    b->slot=free;
    if (current.token[free]) return fetch(b,free);
    cached_slot=0;
    memset(&b->page,0,sizeof(b->page)); b->page.version=2;
    return DN_OK;
}

static u16 publish(Book *b,u8 undo)
{
    if (undo) {
        u16 s=index_io(&other,side^1,0);
        if (s) return s;
        if ((u16)(other.generation+1)!=current.generation) return DN_STALE;
    } else {
        u16 i=b->slot;
        other=current;
        if (!other.token[i] && i) ++other.used;
        if (other.used+dictionary.layers[1].pages>N) return DN_FULL;
        if (!b->live) {
            u16 s=index_io(&current,side,1);
            if (s) return s;
        }
        u8 t=other.token[i]&127;
        other.token[i]=t>=126 ? 1 : t+1;
        other.changed=i;
        if (b->reset)
            for (u16 j=1;j<N;j++) if (other.token[j]) other.token[j]|=MASK;
        u16 s=page_io(&other,i,b->draft,1);
        if (s) return s;
    }
    other.generation=current.generation+1;
    u16 s=index_io(&other,side^1,1);
    if (s) { ready=0; return s; }
    current=other; side^=1;
    select_index(b);
    return DN_OK;
}

u16 module_main(u16 op,void *arg)
{
    Book *b=arg;
    if (!ready) {
        u16 s=mount(b);
        if (s) return s;
    }
    if (op==BOOK_INIT) return DN_OK;
    if (op==BOOK_ROUTE) return route(b);
    if (op==BOOK_PREVIOUS) {
        u16 s=index_io(&other,side^1,0);
        if (s) return s;
        if ((u16)(other.generation+1)!=current.generation) return DN_MISSING;
        return restore(&other,b,b->draft);
    }
    return publish(b,op==BOOK_UNDO);
}
