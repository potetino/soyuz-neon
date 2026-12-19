#include "semantic_frame.h"
#include "alias.h"

static char input[LINE_MAX+1];
static const char *next(const char *s)
{
    while (*s && *s!=' ') s++;
    while (*s==' ') s++;
    return s;
}
static u8 currency(const char *s)
{
    return phrase_matches(s,"рублей\0рубль\0рубля\0руб\0руб.\0р.\0",0)!=0;
}
static u16 money(Frame *f,char *s)
{
    /* Locate a sum separately from the subject. Require exactly one predicate. */
    u8 n=0,amount=0,verb=0,after_sum=0;
    while (*s) {
        char *word=s;
        while (*s && *s!=' ') s++;
        if (*s) *s++=0;
        while (*s==' ') s++;
        if (*word>='0' && *word<='9') {
            if (amount || !decimal(word) || text_length(word)>5) return DN_INVALID;
            text_copy(f->cost,word,sizeof(f->cost));amount=1;after_sum=1;
        } else if (currency(word)) {
            if (!after_sum || (f->missing==ASK_AMOUNT && *s)) return DN_INVALID;
            after_sum=0;
        } else if (f->missing==ASK_AMOUNT) return DN_INVALID;
        else if (phrase_matches(word,"потратил\0потратила\0заплатил\0заплатила\0отдал\0отдала\0ушло\0обошелся\0обошёлся\0обошлась\0",0)) {
            after_sum=0;
            if (verb++) return DN_INVALID;
        } else {
            after_sum=0;
            if (!n && phrase_matches(word,"в\0за\0на\0я\0",0)) continue;
            if (n && verb && same(word,"в") && *s>='0' && *s<='9') continue;
            u8 len=text_length(word);
            if (n+len+(n!=0)>25) return DN_TEXT_LIMIT;
            if (n) f->text[n++]=' ';
            memcpy(f->text+n,word,len);n+=len;f->text[n]=0;
        }
    }
    if (f->missing==ASK_AMOUNT) return amount?DN_OK:DN_INVALID;
    if (!verb) return DN_UNHANDLED;
    if (!n) return DN_INVALID;
    f->intent=SPENT;
    return DN_OK;
}
u16 module_main(u16 op,void *arg)
{
    (void)op;
    Parse *r=arg;
    Frame *f=r->frame;
    text_copy(input,r->line,sizeof(input));
    u8 n=text_length(input);
    if (n && input[n-1]=='?') input[--n]=0;
    const char *s=input;
    if (f->missing==ASK_AMOUNT) return money(f,input);
    if (phrase_matches(s,"что ещё надо купить\0что еще надо купить\0что взять в магазине\0",0)) {
        f->intent=BUY;return DN_DONE;
    }
    if (phrase_matches(s,"что мне надо сделать\0какие дела остались\0что осталось сделать\0",0)) {
        f->intent=DUTY;return DN_DONE;
    }
    const char *period=phrase_matches(s,"сколько денег потрачено\0сколько ушло\0",1);
    if (period) {
        f->intent=SPENT;
        text_copy(f->text,period,sizeof(f->text));return DN_DONE;
    }
    const char *lead=phrase_matches(s,"у нас\0дома\0",1);
    if (lead) s=lead;
    static const char empty[]="закончилось\0закончилась\0закончились\0закончился\0кончился\0кончилось\0кончились\0кончилась\0";
    const char *item=phrase_matches(s,empty,1);
    if (!item) {
        const char *end=s;
        u8 negative=0;
        while (*end) {
            if (tool_arg(end,"не")) negative=1;
            if (end>s && phrase_matches(end,empty,0)) {
                if (negative) return DN_UNHANDLED;
                char *last=(char*)end;
                while (last>s && last[-1]==' ') --last;
                *last=0;item=s;
                break;
            }
            end=next(end);
        }
    }
    if (!item) item=phrase_matches(s,"в список покупок добавь\0добавь в список покупок\0купи\0купить бы\0",1);
    f->intent=BUY;
    if (!item) {
        item=phrase_matches(s,"запиши в дела\0в список дел добавь\0запиши задачу\0добавь в дела\0добавь дело\0",1);
        if (item) f->intent=DUTY;
    }
    if (!item) {
        const char *action=phrase_matches(s,"нужно\0надо\0не забыть\0запиши что надо\0запиши что нужно\0в магазине надо\0в магазине\0",1);
        if (action) {
            item=phrase_matches(action,"купить\0докупить\0взять\0купи\0",1);
            if (!item) {
                if (!phrase_matches(action,"полить\0забрать\0позвонить\0оплатить\0отнести\0проверить\0заехать\0сходить\0написать\0",1))
                    return DN_UNHANDLED;
                f->intent=DUTY;item=action;
            }
        }
    }
    if (!item) {
        if (phrase_matches(s,"на\0за\0",1)) {
            const char *p=s;
            while (*p && !phrase_matches(p,"ушло\0заплатил\0заплатила\0отдал\0отдала\0",1)) p=next(p);
            if (!*p) return DN_UNHANDLED;
        }
        return money(f,input);
    }
    if (text_length(item)>39) return DN_TEXT_LIMIT;
    text_copy(f->text,item,sizeof(f->text));
    return DN_OK;
}
