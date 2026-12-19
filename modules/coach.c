#include "abi.h"
#include "learning.h"
#include "v2_file.h"
#include "coach.h"


/* Draft data live only while this overlay is retained. The existing
   learning code checks names, free slots and references, then asks for
   confirmation. This adapter never dispatches an arbitrary command. */
static char subject[KNOW_NAME];
static u8 kind,count,steps[SKILL_STEPS];
static const char *const labels[]={"","помощь","кто","состояние","память","время","задачи","устройства","диски"};

static u8 suitable(const char *s)
{
    if (!*s || text_length(s)>=KNOW_NAME) return 0;
    while (*s) {
        u8 c=*s++;
        if (!(c>='a' && c<='z') && !(c>=0xa0 && c<=0xaf) &&
            !(c>=0xe0 && c<=0xef) && c!='-') return 0;
    }
    return 1;
}

static u16 prompt(Phrase *p,u8 automatic)
{
    if (automatic) {
        if (p->count!=1 || p->tags[0] || !suitable(p->words[0])) return DN_UNHANDLED;
        text_copy(subject,p->words[0],KNOW_NAME);
        ui_text("Не знаю слово "); ui_line(subject);
        ui_line("Можно обучить. Например: Это время");
        return DN_CONFIRM;
    }
    if (p->count!=3 || !suitable(p->words[2])) return DN_INVALID;
    const char *type=p->words[1];
    if (text_equal(type,"план") && text_equal(p->words[0],"сохрани")) {
        if (!plan_size || plan_size>SKILL_STEPS) return DN_MISSING;
        kind=S_SKILL;
        text_copy(subject,p->words[2],KNOW_NAME);
        count=plan_size;
        memcpy(steps,plan_steps,count);
        return DN_DONE;
    }
    if (text_equal(type,"порядку")) {
        if (!suggested) {
            ui_line("Сначала повторите 2 или 3 запроса два раза.");
            return DN_MISSING;
        }
        kind=S_SKILL;
        text_copy(subject,p->words[2],KNOW_NAME);
        count=suggested;
        memcpy(steps,recent+6-count,count);
        suggested=0;
        return DN_DONE;
    }
    if (text_equal(type,"слову") || text_equal(type,"синониму")) kind=S_SYN;
    else if (text_equal(type,"навыку")) kind=S_SKILL;
    else if (text_equal(type,"факту")) kind=S_FACT;
    else return DN_INVALID;
    text_copy(subject,p->words[2],KNOW_NAME);
    count=0;
    if (kind==S_FACT) ui_line("Введите значение факта. Отмена для выхода.");
    else {
        ui_line("Время, память, задачи, устройства, диски или помощь.");
        ui_line(kind==S_SYN ? "Что означает слово? Назовите одну команду." :
            "Введите шаги по одному. Затем скажите Готово.");
    }
    return DN_CONFIRM;
}

static u16 answer(Phrase *p,u8 hint)
{
    u8 offset=hint ? 1 : 0;
    if (hint) {
        if (p->count==5 && text_equal(p->words[0],"я") &&
            (text_equal(p->words[1],"имел") || text_equal(p->words[1],"имела")) &&
            text_equal(p->words[2],"в") && text_equal(p->words[3],"виду")) offset=4;
        else if (!text_equal(p->words[0],"это")) return DN_UNHANDLED;
        kind=S_SYN;
    }
    if (kind==S_FACT) {
        if (p->count>TOKEN_CAP-3) return DN_INVALID;
        for (u8 i=p->count;i;i--) {
            p->tags[i+2]=p->tags[i-1];
            text_copy(p->words[i+2],p->words[i-1],WORD_CAP);
        }
        p->count+=3;
    } else if (kind==S_SKILL && p->count==1 && text_equal(p->words[0],"готово")) {
        if (!count) return DN_INVALID;
        p->count=3+count;
        for (u8 i=0;i<count;i++) {
            p->tags[3+i]=steps[i];
            text_copy(p->words[3+i],labels[steps[i]],WORD_CAP);
        }
    } else {
        if (p->count!=offset+1) return DN_INVALID;
        u8 action=p->tags[offset];
        if (action==S_DISK) action=A_VOLUMES;
        if (!safe_action(action)) return DN_DENIED;
        if (kind==S_SKILL) {
            if (count>=SKILL_STEPS) return DN_FULL;
            steps[count++]=action;
            ui_text("Шаг "); ui_number(count); ui_text("  "); ui_line(labels[action]);
            ui_line(count<SKILL_STEPS ? "Следующий шаг или Готово." : "Введите Готово.");
            return DN_CONFIRM;
        }
        p->count=5;
        p->tags[3]=S_FOR; p->tags[4]=action;
        text_copy(p->words[3],"для",WORD_CAP);
        text_copy(p->words[4],labels[action],WORD_CAP);
    }
    p->tags[0]=A_LEARN; p->tags[1]=kind; p->tags[2]=0;
    text_copy(p->words[0],"запомни",WORD_CAP);
    text_copy(p->words[1],kind==S_SYN?"синоним":kind==S_SKILL?"навык":"факт",WORD_CAP);
    text_copy(p->words[2],subject,WORD_CAP);
    ui_text(subject); ui_text(" =");
    for (u8 i=kind==S_SYN?4:3;i<p->count;i++) { ui_put(' '); ui_text(p->words[i]); }
    ui_put('\n');
    return DN_OK;
}

u16 module_main(u16 op,void *arg)
{
    if (op==COACH_UNKNOWN) return prompt(arg,1);
    if (op==COACH_LEARN) {
        Phrase *input=arg;
        if (text_equal(input->words[0],"исправь")) {
            if (input->count!=5 || !text_equal(input->words[1],"слово") ||
                !suitable(input->words[2]) || !text_equal(input->words[3],"на") ||
                !safe_action(input->tags[4])) {
                ui_line("Пример: Исправь слово лазурь на задачи");
                return DN_DENIED;
            }
            text_copy(input->words[0],"измени",WORD_CAP);
            text_copy(input->words[1],"слово",WORD_CAP);
            text_copy(input->words[3],"для",WORD_CAP);
            input->tags[0]=A_LEARN; input->tags[1]=S_SYN; input->tags[3]=S_FOR;
            ui_text(input->words[2]); ui_text(" = "); ui_line(input->words[4]);
            return DN_OK;
        }
        u16 rc=prompt(arg,0);
        if (rc==DN_DONE) {
            Phrase *p=arg;
            p->count=1;
            text_copy(p->words[0],"готово",WORD_CAP);
            return answer(p,0);
        }
        if (rc==DN_INVALID) ui_line("Пример: Научи слову куранты / Научи навыку утро");
        return rc;
    }
    u16 rc=answer(arg,op==COACH_HINT);
    if (rc==DN_INVALID || rc==DN_DENIED || rc==DN_FULL)
        ui_line("Не записано. Введите одну безопасную команду или Отмена.");
    return rc;
}
