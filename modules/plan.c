#include "abi.h"
#include "learning.h"
#include "coach.h"
#include "personal.h"
#include "alarm.h"
#include "window.h"
#include "dialogue.h"
#include "tools_ui.h"

#include "banks.h"
#include "native.h"
#include "desk.h"
#include "correction.h"
#include "book.h"
#include "compiler.h"
/* Parse every step before the first call. No argument string is executable. */
static u8 query(const Phrase *p,u8 i,u8 end)
{
    u8 action=0;
    for (;i<end;i++) {
        const char *w=p->words[i];
        u8 tag=p->tags[i];
        if (text_equal(w,"покажи") || text_equal(w,"выведи") || text_equal(w,"скажи") ||
            text_equal(w,"мне") || text_equal(w,"пожалуйста") || text_equal(w,"список") ||
            text_equal(w,"текущее") || text_equal(w,"свободную")) continue;
        if (tag==S_DISK || text_equal(w,"диски")) tag=A_VOLUMES;
        if (text_equal(w,"озу")) tag=A_MEMORY;
        if (tag<A_STATUS || !safe_action(tag) || (action && action!=tag)) return 0;
        action=tag;
    }
    return action;
}

#define eq(i,x) text_equal(p->words[i],x)

static const char *const names[]={"","","","состояние","память","время","задачи","устройства","диски"};

static u8 parse_steps(const Phrase *p,u8 first,u8 end,u8 *steps)
{
    u8 n=0;
    for (u8 i=first;i<=end;i++) {
        if (i<end && !eq(i,"затем") && !eq(i,"потом") && !eq(i,"далее") && !eq(i,"и")) continue;
        if (n==SKILL_STEPS || !(steps[n]=query(p,first,i))) return 0;
        ++n;
        first=i+1;
    }
    return n;
}

static u16 run(const u8 *steps,u8 n)
{
    for (u8 j=0;j<n;j++) {
        u16 status=know_dispatch(steps[j]);
        if (status) return status;
    }
    return DN_DONE;
}

static u16 preview(void)
{
    if (!plan_size) ui_line("Нет плана. Пример: План время затем память");
    else {
        for (u8 i=0;i<plan_size;i++) {
            ui_number(i+1); ui_text(". "); ui_line(names[plan_steps[i]]);
        }
        ui_line("Выполни план / Сохрани план утро");
    }
    return DN_DONE;
}

static u16 plan(const Phrase *p)
{
    u8 steps[SKILL_STEPS];
    if (p->count==2 && eq(1,"план")) {
        if (eq(0,"покажи")) return preview();
        if (eq(0,"выполни")) return plan_size?run(plan_steps,plan_size):preview();
    }
    u8 last=plan_size;
    plan_size=0;
    u8 n=parse_steps(p,1,p->count,steps);
    if (n<2) {
        ui_line("Не выполнено. Пример: Сначала время затем память потом задачи");
        return DN_DONE;
    }
    u8 repeated=last==n && !memcmp(plan_steps,steps,n);
    memcpy(plan_steps,steps,n);
    plan_size=n;
    if (eq(0,"план")) return preview();
    u16 rc=run(steps,n);
    if (rc==DN_DONE && repeated) ui_line("Повтор плана. Сделать навыком? Сохрани план осмотр");
    return rc;
}

/* Read-only inference. Validate both branches before reading a fact or
   dispatching anything. Unknown data must never trigger the else branch. */
static u16 number(const char *s)
{
    u16 result=0;
    while (*s) {
        if (*s<'0' || *s>'9' || result>409) return 0;
        result=result*10+*s++-'0';
    }
    return result<=4096?result:0;
}

static u16 condition(Phrase *p,u8 check)
{
    u8 yes[SKILL_STEPS],no[SKILL_STEPS],a=1,b,n=0,m=0,truth;
    while (a<p->count && !eq(a,"то")) ++a;
    if (a>=p->count) goto bad;
    for (b=a+1;b<p->count && !eq(b,"иначе");b++) {}
    n=parse_steps(p,a+1,b,yes);
    if (!n || (b<p->count && !(m=parse_steps(p,b+1,p->count,no))) ||
        n+m>SKILL_STEPS) goto bad;
    if (a>=4 && eq(1,"факт")) {
        if (text_length(p->words[2])>=KNOW_NAME) goto bad;
        char value[FACT_VALUE];
        u8 pos=0;
        for (u8 j=3;j<a;j++) {
            u8 len=text_length(p->words[j]);
            if (pos+len+(j!=3)>=FACT_VALUE) goto bad;
            if (j!=3) value[pos++]=' ';
            memcpy(value+pos,p->words[j],len);
            pos+=len;
        }
        value[pos]=0;
        if (check) return DN_OK;
        book.phrase=p;
        book.slot=0;
        p->tags[1]=S_FACT;
        u16 rc=module_call(MOD_BOOK,BOOK_ROUTE,&book);
        if (rc) return rc;
        const Knowledge *k=book.slot?&book.page:book.base;
        u8 i=0;
        while (i<FACTS && !text_equal(k->facts[i].key,p->words[2])) ++i;
        if (i==FACTS) {
            ui_line("Факт неизвестен. Ни одна ветвь не выполнена.");
            return DN_DONE;
        }
        ui_text(p->words[2]); ui_text(" = "); ui_line(k->facts[i].value);
        truth=text_equal(k->facts[i].value,value);
    } else if (a==5 && eq(1,"свободно") && (eq(2,"больше") || eq(2,"меньше")) && eq(4,"киб")) {
        u16 limit=number(p->words[3]),free=bank_available()*8;
        if (!limit) goto bad;
        if (check) return DN_OK;
        ui_text("Свободно "); ui_number(free); ui_line(" КиБ");
        truth=eq(2,"больше")?free>limit:free<limit;
    } else goto bad;
    ui_line(truth?"Условие выполнено.":"Условие не выполнено.");
    return truth?run(yes,n):run(no,m);
bad:
    if (check) return DN_INVALID;
    ui_line("Пример: Если свободно больше 512 КиБ то задачи иначе память");
    return DN_DONE;
}

/* Compute the largest contiguous free extent from a read-only snapshot.
   The plan module is included in the count until its caller drops it. */
static u16 explain(Phrase *p)
{
    u16 size=0;
    if (eq(0,"хватит")) {
        if (p->count!=6 || !eq(1,"ли") || !eq(2,"памяти") || !eq(3,"на") ||
            !eq(5,"киб") || !(size=number(p->words[4]))) {
            ui_line("Пример: Хватит ли памяти на 512 КиБ?");
            return DN_DONE;
        }
    } else if (!(p->count==3 && eq(1,"мало") && eq(2,"памяти")) &&
        !(p->count==6 && eq(1,"у") && eq(2,"меня") && eq(3,"осталось") && eq(4,"мало") && eq(5,"памяти")))
    {
        ui_line("Пример: Почему мало памяти?");
        return DN_DONE;
    }
    Lease list[LEASE_COUNT];
    bank_snapshot(list);
    u16 avail=bank_available(),at=system_pages,max=0,slots=0,used=0;
    u16 totals[8]={0};
    static const char *const category[]={"Модули ОС","Кэш словарей","A2PICO","Редактор",
        "Компилятор","Графика","Программы DNX","Прочее"};
    for (u8 i=0;i<LEASE_COUNT;i++) {
        const Lease *l=list+i;
        if (!l->pages) { if (l->serial!=0xffff) ++slots; continue; }
        u16 id=l->owner;
        u8 k=id==MODULE_OWNER?0:id==DICT_OWNER?1:id==COLOR_OWNER?2:id==EDITOR_OWNER?3:
            id==NCC_OWNER?4:(id==SURFACE_OWNER || id==IMAGE_OWNER || id==GALLERY_OWNER)?5:
            (id>=NATIVE_OWNER_FIRST && id<NATIVE_OWNER_FIRST+NATIVE_TASK_LIMIT)?6:7;
        totals[k]+=l->pages;
        used+=l->pages;
    }
    if (used+avail+system_pages!=arena_pages) return DN_FORMAT;
    while (at<arena_pages) {
        u16 next=arena_pages,len=0;
        for (u8 i=0;i<LEASE_COUNT;i++)
            if (list[i].pages && list[i].first>=at && list[i].first<next) {
                next=list[i].first;
                len=list[i].pages;
            }
        if (next-at>max) max=next-at;
        at=next+len;
    }
    ui_text("Свободно "); ui_number(avail*8); ui_text(" КиБ. Подряд до ");
    ui_number(max*8); ui_line(" КиБ.");
    if (size) {
        u16 need=(size+7)/8;
        ui_text("Нужно банков по 8 КиБ: "); ui_number(need); ui_put('\n');
        if (need>avail) { ui_text("Не хватает "); ui_number((need-avail)*8); ui_line(" КиБ."); }
        else if (!slots) ui_line("Нет свободных дескрипторов.");
        else if (need>max) ui_line("Объем есть, но нет непрерывного участка.");
        else ui_line("Хватит. Есть непрерывный участок и дескриптор.");
        return DN_DONE;
    }
    ui_text("ОЗУ "); ui_number(ram_banks*8); ui_text(" КиБ, вне пула ");
    ui_number((ram_banks-avail-used)*8); ui_line(" КиБ.");
    u8 biggest=0;
    for (u8 i=0;i<8;i++) if (totals[i]) {
        ui_text(category[i]); ui_text("  "); ui_number(totals[i]*8); ui_line(" КиБ");
        if (totals[i]>totals[biggest]) biggest=i;
    }
    ui_text("Больше всего в пуле: "); ui_line(category[biggest]);
    if (CONTEXT_COUNT) ui_line("Свернутые задачи хранят данные. Проверьте: Покажи задачи");
    return DN_DONE;
}
static u16 memory(Phrase *p)
{
    u8 read=eq(0,"вспомни") || eq(0,"как");
    if (eq(0,"вспомни")) {
        if (p->count!=2 || p->tags[1]==S_SKILL || p->tags[1]==S_FACT ||
            p->tags[1]==S_SYN || (p->words[1][0]>='0' && p->words[1][0]<='9')) return DN_UNHANDLED;
        text_copy(p->words[2],p->words[1],WORD_CAP);
        p->count=3;
    } else if (eq(0,"как") || eq(0,"меня")) {
        if (read) {
            if (p->count!=3 || !eq(1,"меня") || !eq(2,"зовут")) return DN_UNHANDLED;
        } else {
            if (p->count!=3 || !eq(1,"зовут")) return DN_INVALID;
            text_copy(p->words[3],p->words[2],WORD_CAP);
            p->count=4;
        }
        text_copy(p->words[2],"имя",WORD_CAP);
    } else if (p->count<4 || !eq(1,"что")) return DN_INVALID;
    p->tags[0]=read?A_KNOW:A_LEARN;
    p->tags[1]=S_FACT;
    text_copy(p->words[0],read?"покажи":"запомни",WORD_CAP);
    text_copy(p->words[1],"факт",WORD_CAP);
    for (u8 i=2;i<p->count;i++) p->tags[i]=0;
    return DN_OK;
}

u16 module_main(u16 op,void *arg)
{

    static u8 target, music, hide;
    static char sum[16];
    if (op==RULE_CHECK || op==RULE_RUN) {
        Phrase *p=arg;
        if (!p->count) return DN_INVALID;
        if (eq(0,"если")) return condition(p,op==RULE_CHECK);
        if (!eq(0,"сначала")) return DN_INVALID;
        u8 ids[SKILL_STEPS],n=parse_steps(p,1,p->count,ids);
        if (!n) return DN_INVALID;
        return op==RULE_CHECK?DN_OK:run(ids,n);
    }
    if (op==PLAN_ABORT || (op==PLAN_CLOCK && target)) {
        u16 rc=op==PLAN_ABORT?DN_OK:module_call(target,op,0);
        if (target && (target!=MOD_DAY || !alarm_state.personal)) module_drop(target);
        target=0;
        return rc;
    }
    if (op==PLAN_ROUTE) {
        target=music=hide=0;
        sum[0]=0;
        PhraseInput *req=arg;
        Phrase *p=req->phrase;
        const char *s=req->line;
        u8 goal=eq(0,"цель") || eq(0,"цели") || eq(0,"заметка") ||
            (p->count>1 && ((eq(1,"цель") && (eq(0,"исправь") || eq(0,"откати"))) ||
                            (eq(0,"вспомни") && eq(1,"заметку"))));
        u16 home=module_call(MOD_ASSIST,PERSON_SELECT,arg);
        if (home && (home<MOD_HOUSE || home>MOD_ROUTINE)) return home;
        if (home || goal || eq(0,"группа") || eq(0,"правило") || eq(0,"правила") || eq(0,"автозапуск") ||
            (p->count>1 && ((eq(0,"покажи") && eq(1,"правила")) ||
             ((eq(0,"удали") || eq(0,"выполни")) && eq(1,"правило"))))) {
            if (window_active || s==rewritten) return DN_DENIED;
            target=home?home:goal?MOD_GOALS:eq(0,"группа")?MOD_BATCH:MOD_RULES;
            u16 rc=module_call(target,op,arg);
            if (rc!=DN_CONFIRM) { if (target!=MOD_DAY || !alarm_state.personal) module_drop(target); target=0; }
            return rc?rc:DN_DONE;
        }
        if (eq(0,"сначала") || (p->count>1 && eq(0,"план")) || (p->count>=2 && eq(1,"план") &&
             (eq(0,"покажи") || eq(0,"выполни")))) return plan(p);
        if (p->count>1 && eq(0,"если")) {
            plan_size=0;
            return condition(p,0);
        }
        if (eq(0,"почему") || eq(0,"хватит")) return explain(p);
        if (eq(0,"вспомни") || eq(0,"запомни") || eq(0,"меня") || eq(0,"как")) return memory(p);
        if (eq(0,"научи") || eq(0,"исправь") || (eq(0,"сохрани") && eq(1,"план"))) {
            u16 result=module_call(MOD_COACH,COACH_LEARN,p);
            if (result==DN_CONFIRM) return PLAN_TEACH;
            module_drop(MOD_COACH);
            return result;
        }
        if (eq(0,"объясни") || eq(0,"расскажи") || eq(0,"разбери") ||
            eq(1,"тему") || eq(0,"подробнее") || eq(0,"что")) {
            u16 result=module_call(MOD_GUIDE,COACH_REFERENCE,p);
            module_drop(MOD_GUIDE);
            return result?result:DN_DONE;
        }
        if (window_active || s==rewritten) return DN_DENIED;
        const char *calc=tool_arg(s,"запусти калькулятор и");
        if (!calc) calc=tool_arg(s,"открой калькулятор и");
        if (calc) {
            const char *a=tool_arg(calc,"сложи");
            if (!a) return DN_INVALID;
            u8 pos=0;
            for (u8 i=0;i<2;i++) {
                u8 start=pos;
                while (*a>='0' && *a<='9' && pos-start<6) sum[pos++]=*a++;
                if (pos==start || (*a && *a!=' ')) return DN_INVALID;
                while (*a==' ') ++a;
                if (!i) {
                    a=tool_arg(a,"и");
                    if (!a) return DN_INVALID;
                    sum[pos++]='+';
                }
            }
            sum[pos]=0;
            if (*a) return DN_INVALID;
            ui_text("Открыть калькулятор и вычислить "); ui_text(sum); ui_line("? Да / Нет");
            return DN_CONFIRM;
        }
        const char *tail=tool_arg(s,"запусти аргон");
        if (!tail) tail=tool_arg(s,"открой аргон");
        if (!tail) return DN_UNHANDLED;
        const char *clock=tool_arg(tail,"модем");
        if (!clock) clock=tool_arg(tail,"и");
        if (!clock) clock=tail;
        hide=tool_word(clock,"играй всю музыку затем сверни");
        if (hide || tool_word(clock,"играй всю музыку") || tool_word(clock,"включи всю музыку")) {
            music=1;
            ui_line(hide?"Открыть АРГОН, играть всю музыку и свернуть? Да / Нет":
                         "Открыть АРГОН и играть всю музыку? Да / Нет");
            return DN_CONFIRM;
        }
        const char *rest=tool_arg(clock,"получи");
        if (!rest) rest=tool_arg(clock,"установи");
        if (rest) clock=rest;
        if (!tool_word(clock,"время из сети") && !tool_word(clock,"время по сети") &&
            !tool_word(clock,"время по сети?") && !tool_word(clock,"время из сети?") &&
            !tool_word(clock,"синхронизируй время")) {
            ui_line("Уточните план. Пример: Запусти Аргон и получи время по сети");
            return DN_DONE;
        }
        ui_line("Открыть АРГОН и установить время по сети?");
        ui_line("Введите Да или Нет.");
        return DN_CONFIRM;
    }
    if (op==PLAN_CLOCK) {
        WindowStart start={.module=sum[0]?MOD_CALC:MOD_ARGON,.mode=WIN_LANGUAGE};
        u16 rc=window_request(WIN_START,&start);
        if (rc || window_active!=WIN_LANGUAGE || window_app!=start.module)
            return rc?rc:DN_BUSY;
        char line[24];
        text_copy(line,sum[0]?sum:music?"играй всю музыку":"время по сети",sizeof(line));
        rc=window_request(WIN_LINE,line);
        if (!rc && hide && window_app==MOD_ARGON && window_active==WIN_LANGUAGE)
            rc=window_request(WIN_SHOW_DIALOG,0);
        return rc;
    }
    return DN_UNHANDLED;
}
