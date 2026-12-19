#include "abi.h"
#include "v2_file.h"
#include "morph.h"
#include "morph_data.h"

/* Cache only checked pages. A stale extent is re-resolved on a mismatch.
   Both the CRC and the exact key must match. No code or commands in the file. */
#define PAGES (sizeof(morph_index)/sizeof(*morph_index))
static u32 lba;
static Block cache[4];
static u16 tag[4];
static u16 fetch(u16 page)
{
    u16 slot=page&3;
    if (tag[slot]==page+1) return DN_OK;
    for (u8 retry=0; retry<2; ++retry) {
        if (!lba) {
            VolumeRequest r={0};
            u16 s=volume_call(V2_MOUNT,&r);
            if (!s) s=v2_named(0,"AI",V2_FIND,&r);
            if (!s) s=v2_named(r.id,"DICT",V2_FIND,&r);
            if (!s) s=v2_named(r.id,"MORPH.DIC",V2_FIND,&r);
            if (!s) s=volume_call(V2_LOCATE,&r);
            if (s || r.bytes!=512UL*PAGES) return s?s:DN_FORMAT;
            lba=V2_BASE+r.offset;
        }
        Block b;
        u16 s=ide_read_lba(lba+page,&b);
        if (s) { lba=0; return s; }
        const u16 *h=(void *)&b;
        if (h[0]==page && h[255]==morph_index[page].crc && crc16(CRC_START,&b,510)==h[255]) {
            cache[slot]=b;
            tag[slot]=page+1;
            return DN_OK;
        }
        lba=0;
    }
    return DN_CRC;
}

static u16 lookup(Morph *m)
{
    u16 n=text_length(m->key);
    if (n<3 || n>=WORD_CAP || (u8)m->key[0]<0xa0) return DN_MISSING;
    u16 hash=crc16(CRC_START,m->key,n),lo=0,hi=PAGES;
    while (hi-lo>1) {
        u16 mid=(hi+lo)>>1;
        if (morph_index[mid].low<=hash) lo=mid;
        else hi=mid;
    }
    u16 rc=fetch(lo);
    if (rc) return rc;
    const u8 *b=cache[lo&3].bytes;
    for (u16 at=2;at<510 && b[at];) {
        const u8 *p=b+at;
        if (at>506 || *p>=WORD_CAP || p[1]>*p || p[1]+p[2]>=WORD_CAP ||
            at+4+*p+p[2]>509) return DN_FORMAT;
        if (*p==n && !memcmp(p+4,m->key,n)) {
            memcpy(m->normal,p+4,p[1]);
            memcpy(m->normal+p[1],p+4+n,p[2]);
            m->normal[p[1]+p[2]]=0;
            return 256+p[3];
        }
        at+=4+*p+p[2];
    }
    return DN_MISSING;
}

/* Only unambiguous nominal roles, never an inferred verb. */
static u8 role(const char *key)
{
    static const struct {const char *word; u8 role;} map[]={
        {"память",R_MEM},{"оперативка",R_MEM},{"устройство",R_DEVICE},
        {"оборудование",R_DEVICE},{"задача",R_TASK},{"процесс",R_TASK},
        {"редактор",R_EDITOR},{"блокнот",R_EDITOR},{"калькулятор",R_CALC},
        {"считалка",R_CALC},{"проводник",R_FILES},{"настройка",R_SETUP},
        {"параметр",R_SETUP},{"документ",R_DOCS},{"директория",R_DIR},
        {"каталог",R_DIR},{"папка",R_DIR},{"система",R_SYS},
        {"компьютер",R_SYS},{"системный",R_SYS},{"свободный",R_ASK},
        {"доступный",R_ASK},{"файловый",R_FS},{"текстовый",R_TEXT},
        {"имя",R_SELF},{"сведение",R_FILL},{"программа",R_APP},
        {"приложение",R_APP},{"плата",R_DEVICE},{"диск",R_DISK}
    };
    for (u8 i=0;i<sizeof(map)/sizeof(*map);++i)
        if (text_equal(key,map[i].word)) return map[i].role;
    return 0;
}

u16 module_main(u16 op, void *arg)
{
    if (op==MORPH_ROLE) {
        static const struct {const char *word;u8 role;} extras[]={
            {"сведения",R_FILL},{"данные",R_FILL},{"об",R_FILL},{"о",R_FILL},
            {"обо",R_FILL},{"про",R_FILL},{"тут",R_FILL},{"есть",R_ASK},
            {"скажи-ка",R_ASK},{"сказать",R_ASK},{"я",R_FILL},
            {"и",R_UNKNOWN},{"плату",R_DEVICE},{"плате",R_DEVICE},
            {"подключенных",R_DEVICE},{"редактирования",R_EDITOR},
            {"установленных",R_UNKNOWN},{"настройка",R_SETUP},
            {"информацию",R_FILL},{"информация",R_FILL},{"системные",R_SYS},
            {"системную",R_SYS},{"каков",R_ASK},{"объем",R_ASK},
            {"оперативки",R_MEM},{"оперативке",R_MEM},{"оперативка",R_MEM},
            {"откроешь",R_OPEN},{"включите",R_RUN},{"покажите",R_SHOW},
            {"показать",R_SHOW},{"подскажите",R_ASK},{"доступной",R_ASK},
            {"назови",R_ASK},{"устройствах",R_DEVICE},{"параметры",R_SETUP}
        };
        for (u8 i=0;i<sizeof(extras)/sizeof(*extras);++i)
            if (text_equal(arg,extras[i].word)) return 256+extras[i].role;
    }
    Morph m={.key=arg};
    u16 code=lookup(op==MORPH_NORMAL?arg:&m);
    if (op==MORPH_NORMAL) return code;
    if (op==MORPH_ROLE) return code<256?code:256u+role(m.normal);
    if (code<256) {
        if (code==DN_MISSING) ui_line("Этой формы нет в словаре.");
        else ui_line("Ошибка чтения словаря форм.");
        return DN_OK;
    }
    static const char *const pos[]={"","существительное","прилагательное","инфинитив","глагол"};
    static const char *const cases[]={"","именительный","родительный","дательный","винительный","творительный","предложный"};
    u8 flags=code;
    if (!(flags&7) || (flags&7)>4 || (flags>>4)==7) return DN_FORMAT;
    ui_text("Начальная форма: "); ui_line(m.normal);
    ui_line(pos[flags&7]);
    if (flags&128) ui_line("Возможны разные формы.");
    else if (flags>>4) {
        ui_text(flags&8?"Мн. число, ":"Ед. число, ");
        ui_line(cases[flags>>4]);
    }
    return DN_OK;
}
