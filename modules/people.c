#include "personal.h"
#include "calendar.h"
typedef struct {char name[20],phone[18]; u8 day,month;} Contact;
_Static_assert(sizeof(Contact)*12==480,"contacts");
static HomeFile draft;
static const char *const months[]={"","января","февраля","марта","апреля","мая","июня","июля","августа","сентября","октября","ноября","декабря"};
static void show(const Contact *c)
{
    ui_text(c->name);
    if (*c->phone) {ui_text("  тел. ");ui_text(c->phone);}
    if (c->day) {ui_text("  ");ui_number(c->day);ui_put(' ');ui_text(months[c->month]);}
    ui_put('\n');
}
static u8 correct(const char *s)
{
    if (*s=='+') s++;
    if (!*s) return 0;
    while (*s) {if (*s<'0'||*s>'9') return 0; s++;}
    return 1;
}
u16 module_main(u16 op,void *arg)
{
    if (op==PLAN_CLOCK) {
        u16 rc=person_save(&draft);
        if (!rc) ui_line("Контакты обновлены.");
        return rc;
    }
    Phrase *p=((PhraseInput*)arg)->phrase;
    u16 rc=person_load(PHONE,&draft);
    if (rc) return rc;
    Contact *all=(void*)draft.data.bytes;
    u8 list=IS(0,"контакты"),del=IS(0,"удали"),write=IS(0,"запомни");
    u8 birth=IS(0,"день")||IS(0,"когда")||(write && IS(1,"день"));
    u8 key=birth?(IS(0,"когда")?3:write?3:2):IS(0,"телефон")?1:2;
    if (birth && key<p->count && IS(key,"у")) key++;
    if ((list && p->count!=1) || (!list && (key>=p->count || text_length(p->words[key])>=20))) return DN_INVALID;
    Contact *empty=0,*c=0,*candidate=0;
    u8 matches=0;
    for (u8 i=0;i<12;i++) {
        Contact *x=all+i;
        if (!field(x->name,20) || !field(x->phone,18) || (x->phone[0] && !correct(x->phone)) ||
            x->month>12 || (!x->month!=!x->day) || (x->month && x->day>month_length(x->month,0))) return DN_FORMAT;
        if (!x->name[0]) {if (!empty) empty=x;continue;}
        if (!list && same(x->name,p->words[key])) c=x;
        /* Dative lookup is read-only. Never merge or delete by a guessed name. */
        if (IS(0,"как")) {
            const char *q=p->words[key];
            u8 len=text_length(q);
            if (len>2 && len==text_length(x->name) && !memcmp(x->name,q,len-1)) {
                char a=q[len-1],b=x->name[len-1];
                if ((a=='е' && (b=='ы'||b=='и')) || (a=='у' && b=='а') || (a=='ю' && b=='я')) {
                    candidate=x; matches++;
                }
            }
        }
    }
    if (list) {
        ui_line("Телефоны и дни рождения");
        for (u8 i=0;i<12;i++) if (all[i].name[0]) show(all+i);
        return DN_OK;
    }
    if (!write) {
        if (p->count!=key+1) return DN_INVALID;
        if (!c && matches) {
            if (matches>1) {ui_line("Уточните имя. Введите Контакты.");return DN_OK;}
            c=candidate;
        }
        if (!c) {ui_line("Нет такого контакта. Проверьте имя.");return DN_OK;}
        if (del) {
            ui_text("Удалить контакт? ");show(c);memset(c,0,sizeof(*c));
            return question();
        }
        show(c);
        if (birth && !c->day) ui_line("День рождения не указан.");
        if (!birth && !c->phone[0]) ui_line("Телефон не указан.");
        return DN_OK;
    }
    if (c) {ui_text("Было: ");show(c);}
    else {
        if (!empty) return DN_FULL;
        c=empty;text_copy(c->name,p->words[key],20);
    }
    if (birth) {
        u16 day=0,month=0;
        if (p->count==key+3) {
            day=decimal(p->words[key+1]);
            month=1;
            while (month<=12 && !IS(key+2,months[month])) month++;
        } else if (p->count==key+2) {
            const char *d=p->words[key+1];
            u8 n=0;
            while (n<2 && d[n]>='0' && d[n]<='9') {day=day*10+d[n]-'0';n++;}
            if (d[n]=='.' && text_length(d+n+1)<=2) month=decimal(d+n+1);
        }
        if (!month || month>12 || !day || day>month_length(month,0)) {
            ui_line("Проверьте дату. Например: 15 марта");return DN_OK;
        }
        c->day=day; c->month=month;
    } else {
        const char *s=((PhraseInput*)arg)->line;
        for (u8 i=0;i<=key;i++) {
            while (*s && *s!=' ') s++;
            while (*s==' ') s++;
        }
        if (!correct(s) || text_length(s)>17) {
            ui_line("Укажите номер в той же строке. Например:");
            ui_text("Запомни телефон ");ui_text(c->name);ui_line(" 12345");
            return DN_OK;
        }
        text_copy(c->phone,s,18);
    }
    ui_text("Записать: ");show(c);
    return question();
}
