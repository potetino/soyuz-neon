#include "semantic_frame.h"
#include "alias.h"
#include "calendar.h"

static Frame context;
static HomeFile profile;
typedef struct {u16 set,minute;} Work;
static Work *work(void) {return (void*)profile.data.bytes;}
static u16 load_work(void)
{
    u16 rc=person_load(WORKTIME,&profile);
    if (rc) return rc;
    return work()->set>1 || work()->minute>=1440?DN_FORMAT:DN_OK;
}
static void stamp(char *out,u16 value)
{
    u16 h=value/60,m=value%60;
    out[0]='0'+h/10;out[1]='0'+h%10;out[2]=':';
    out[3]='0'+m/10;out[4]='0'+m%10;out[5]=0;
}
static u16 ask(Frame *f,u8 slot,const char *question)
{
    f->missing=slot;
    memcpy(&context,f,sizeof(*f));
    ui_line(question);
    return SEM_ASK;
}
static u16 clarify(void)
{
    ui_line("Уточните дату и время. Пример: на дату 2027-01-02 в 10:00");
    return DN_DONE;
}
static u16 parse(u16 id,const char *s,Frame *f)
{
    Parse in={s,f};
    u16 rc=module_call(id,0,&in);
    if (ram_banks<256) module_drop(id);
    return rc;
}
static u16 prepare(Frame *f,char *out)
{
    char time[6];
    if (f->intent==SHIFT || f->at==WORK_TIME) {
        u16 rc=load_work();
        if (rc) return rc;
        if (f->intent==SHIFT) {
            stamp(time,f->at);ui_text("Конец работы: ");ui_line(time);
            return ask(f,ASK_SAVE,"Запомнить это время? Да или Нет.");
        }
        if (!work()->set) {
            ui_line("Не знаю, когда заканчивается ваша работа.");
            return ask(f,ASK_SHIFT,"Во сколько вы заканчиваете работу?");
        }
        f->at=work()->minute;
        stamp(time,f->at);ui_text("После работы: ");ui_line(time);
    }
    if (f->intent==REMIND) {
        if (f->at==NO_TIME) return ask(f,ASK_CLOCK,"Во сколько напомнить? Например: в 18:00");
        if (!*f->text) return ask(f,ASK_NOTE,"О чём напомнить?");
        stamp(time,f->at);
        /* Freeze the target on the first turn, even across midnight. */
        if (!f->day || f->day>36525 || clock_date>36524 || clock_elapsed) return need_date();
        char start[]="напомни на дату 2000-01-01 в 00:00";
        date_on(start+sizeof("напомни на дату ")-1,f->day-1);
        memcpy(start+sizeof(start)-6,time,5);
        return emit(out,start,f->text)?DN_OK:DN_TEXT_LIMIT;
    }
    if (f->intent==SPENT) {
        if (!*f->cost) return ask(f,ASK_AMOUNT,"Сколько рублей? Введите целую сумму.");
        char start[20];emit(start,"расход",f->cost);
        return emit(out,start,f->text)?DN_OK:DN_TEXT_LIMIT;
    }
    if (f->intent!=BUY && f->intent!=DUTY) return DN_INVALID;
    if (!*f->text) return ask(f,ASK_ITEM,f->intent==BUY?"Что купить?":"Какое дело записать?");
    return emit(out,f->intent==BUY?"купи":"добавь дело",f->text)?DN_OK:DN_TEXT_LIMIT;
}
/* Learn a verb by aligning the identical arguments of two examples.
   Only the integer role is persisted. Never interpret a stored string. */
typedef struct {char word[19];u8 code;} Learned;
static u8 valid_word(const char *s)
{
    u8 n=text_length(s);
    if (n<3 || n>18 || phrase_matches(s,"нет\0отмена\0забудь\0научи\0слова\0",0)) return 0;
    for (;*s;s++) {
        u8 c=lower(*s);
        if (!((c>=0xa0 && c<=0xaf)||(c>=0xe0 && c<=0xef)||c==0xf1||(c>='a'&&c<='z'))) return 0;
    }
    return 1;
}
static u16 example(Frame *f,const char *line,char *out)
{
    static const char *const actions[]={"","купи","добавь дело"};
    u16 rc=person_load(VERBS,&profile);
    if (rc) return rc;
    const char *s=tool_arg(line,"научи помощника");
    u8 teach=s!=0,forget=0;
    if (!s) {s=tool_arg(line,"забудь слово помощника");forget=s!=0;}
    if (!s) s=tool_arg(line,"помощник");
    u8 list=tool_word(line,"слова помощника");
    if (!list && !s) return DN_INVALID;
    Learned *words=(void*)profile.data.bytes,*found=0,*empty=0;
    char word[19]={0};
    if (!list) {
        u8 i=0;
        while (*s && *s!=' ' && i<18) word[i++]=lower(*s++);
        if ((*s && *s!=' ') || !valid_word(word)) return DN_INVALID;
        while (*s==' ') s++;
    } else ui_line("Слова помощника");
    for (u8 i=0;i<24;i++) {
        Learned *v=words+i;
        if (!v->code) {if (!empty) empty=v;continue;}
        if (v->code>2 || !field(v->word,19) || !valid_word(v->word)) return DN_FORMAT;
        if (list) {ui_text(v->word);ui_text(" = ");ui_line(actions[v->code]);}
        else if (same(v->word,word)) found=v;
    }
    if (list) {ui_line("Пример: Научи помощника захвати хлеб как купи хлеб");return DN_DONE;}
    if (teach) {
        const char *p=s;
        while (*p && !tool_arg(p,"как")) {
            while (*p && *p!=' ') p++;
            while (*p==' ') p++;
        }
        const char *right=tool_arg(p,"как");
        u8 code=0;
        if (right && p>s+1) {
            char object[40];
            u16 len=p-s-1;
            if (len>39) return DN_INVALID;
            memcpy(object,s,len);object[len]=0;
            for (u8 i=1;i<=2;i++) {
                const char *tail=tool_arg(right,actions[i]);
                if (tail && same(tail,object)) code=i;
            }
        }
        if (!code) {ui_line("Повторите предмет. Пример:");ui_line("Научи помощника захвати хлеб как купи хлеб");return DN_DONE;}
        if (!found) found=empty;
        if (!found) return DN_FULL;
        if (found->code) {ui_text("Было: ");ui_line(actions[found->code]);}
        text_copy(found->word,word,19);found->code=code;
        ui_text(word);ui_text(" = ");ui_line(actions[code]);
    } else {
        if (!found) {ui_line("Не знаю такого слова. Введите Слова помощника.");return DN_DONE;}
        if (!forget) {
            if (!*s) {f->intent=found->code==1?BUY:DUTY;return prepare(f,out);}
            return emit(out,actions[found->code],s)?DN_OK:DN_TEXT_LIMIT;
        }
        if (*s) return DN_INVALID;
        ui_text("Забыть слово ");ui_line(word);memset(found,0,sizeof(*found));
    }
    return ask(f,ASK_WORD,"Изменить словарь помощника? Да или Нет.");
}

static u16 answer(Frame *f,const char *s,char *out)
{
    memcpy(f,&context,sizeof(*f));
    u8 slot=f->missing;
    if (tool_word(s,"отмена") || tool_word(s,"отмени") || tool_word(s,"нет")) {
        ui_line("Отменено.");return DN_DONE;
    }
    if (slot==ASK_WORD) {
        if (!tool_word(s,"да")) return ask(f,slot,"Ответьте Да или Нет.");
        u16 status=person_save(&profile);
        if (!status) ui_line("Словарь помощника обновлён.");
        return status?status:DN_DONE;
    }
    if (slot==ASK_SAVE) {
        if (!tool_word(s,"да")) return ask(f,ASK_SAVE,"Ответьте Да или Нет.");
        work()->set=f->at!=NO_TIME;
        work()->minute=work()->set?f->at:0;
        u16 rc=person_save(&profile);
        if (rc) return rc;
        ui_line(work()->set?"Время окончания работы сохранено.":"Время окончания работы забыто.");
        if (f->intent==SHIFT) return DN_DONE;
    } else if (slot==ASK_CLOCK || slot==ASK_SHIFT) {
        Frame reply={.missing=ASK_CLOCK};
        u16 rc=parse(MOD_WHEN,s,&reply);
        if (rc || reply.day) return ask(f,slot,"Укажите одно время. Например: 18:30. Или Отмена.");
        f->at=reply.at;
        if (slot==ASK_SHIFT) {
            char time[6];stamp(time,f->at);
            ui_text("Конец работы: ");ui_line(time);
            return ask(f,ASK_SAVE,"Запомнить? Да / Только сейчас / Отмена");
        }
    } else if (slot==ASK_AMOUNT) {
        if (parse(MOD_DOMESTIC,s,f)) {
            f->cost[0]=0;
            return ask(f,slot,"Введите от 1 до 65535 рублей или Отмена.");
        }
    } else if (slot==ASK_NOTE || slot==ASK_ITEM) {
        if (tool_word(s,"да") || !*s || text_length(s)>(slot==ASK_NOTE?52:39))
            return ask(f,slot,"Введите короткий текст или Отмена.");
        text_copy(f->text,s,sizeof(f->text));
    } else return DN_INVALID;
    f->missing=0;
    return prepare(f,out);
}
u16 module_main(u16 op,void *arg)
{
    Rewrite *req=arg;
    const char *s=req->input;
    Frame f={.at=NO_TIME};
    if (op==SEM_REPLY) {
        if (context.missing==ASK_SAVE && context.intent==REMIND && tool_word(s,"только сейчас"))
            return prepare(&context,req->output);
        return answer(&f,s,req->output);
    }
    if (tool_word(s,"во сколько я заканчиваю работу?") || tool_word(s,"во сколько я заканчиваю работу") ||
        tool_word(s,"забудь время окончания работы")) {
        u16 rc=load_work();
        if (rc) return rc;
        if (!work()->set) {ui_line("Время окончания работы не задано.");return DN_DONE;}
        char time[6];stamp(time,work()->minute);ui_text("Конец работы: ");ui_line(time);
        if (tool_word(s,"забудь время окончания работы")) {
            f.intent=SHIFT;return ask(&f,ASK_SAVE,"Забыть это время? Да или Нет.");
        }
        return DN_DONE;
    }
    if (op==SEM_HOME && phrase_matches(s,"научи помощника\0забудь слово помощника\0слова помощника\0помощник\0",1))
        return example(&f,s,req->output);
    u16 rc=parse(op==SEM_TIME?MOD_WHEN:MOD_DOMESTIC,s,&f);
    if (rc==DN_UNHANDLED) return rc;
    if (rc==DN_DONE) {
        if (op==SEM_TIME) return DN_DONE;
        const char *verb=f.intent==BUY?"список покупок":f.intent==DUTY?"мои дела":"расходы";
        return emit(req->output,verb,f.text)?DN_OK:DN_TEXT_LIMIT;
    }
    if (rc==DN_INVALID && op==SEM_HOME) {
        ui_line("Уточните расход. Пример: Заплатил за хлеб 150 рублей");
        return DN_DONE;
    }
    if (rc==DN_INVALID) return clarify();
    if (rc) return rc;
    return prepare(&f,req->output);
}
