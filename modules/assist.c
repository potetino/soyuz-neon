#include "personal.h"
#include "v2_file.h"
static const char extension_words[] =
    "запусти калькулятор и\0открой калькулятор и\0"
    "правило\0правила\0покажи правила\0выполни правило\0удали правило\0автозапуск\0группа\0"
    "сначала\0план\0покажи план\0выполни план\0сохрани план\0если\0почему\0хватит\0"
    "запомни что\0вспомни\0меня зовут\0как меня\0"
    "открой аргон модем\0запусти аргон модем\0запусти аргон и\0открой аргон и\0"
    "запусти аргон время\0открой аргон время\0запусти аргон получи\0открой аргон получи\0"
    GOAL_WORDS
    "исправь слово\0разбери\0сохрани тему\0продолжи тему\0забудь тему\0";
#include "alarm.h"
#include "dialog_io.h"
static const char *const paths[]={"","SHOP.P19","CASH.P19","PHONE.P19","AGENDA.P19","PREFS.P19","TODO.P19","WORK.P20","WORDS.P20"};
static u16 storage(HomeFile *f,u8 write)
{
    u16 k=f->data.kind;
    if (!k || k>=PERSON_LAST) return DN_INVALID;
    VolumeRequest r={0};
    u16 rc=write?volume_call(V2_MOUNT,&r):DN_OK;
    if (!rc) rc=v2_named(0,"AI",V2_FIND,&r);
    if (!rc) rc=v2_named(r.id,"MEMORY",V2_FIND,&r);
    if (rc) return rc;
    if (r.kind!=V2_DIRECTORY) return DN_FORMAT;
    u16 dir=r.id,serial=r.serial;
    rc=v2_named(dir,paths[k],V2_FIND,&r);
    if (rc && rc!=DN_MISSING) return rc;
    if (write) {
        if (safe_mode || f->parent!=dir || f->serial!=serial ||
            (f->id?(rc || r.id!=f->id || r.crc!=f->crc || r.bytes!=sizeof(HomeData)):!rc)) return DN_STALE;
        return v2_store(dir,paths[k],&f->data,sizeof(HomeData),f->id?V2_REPLACE:0);
    }
    memset(f,0,sizeof(*f));
    f->parent=dir; f->serial=serial;
    if (rc==DN_MISSING) {
        f->data.magic=0x5048; f->data.kind=k; f->data.version=1;
        return DN_OK;
    }
    if (r.bytes!=sizeof(HomeData)) return DN_FORMAT;
    f->id=r.id; f->crc=r.crc;
    rc=v2_small(&r,&f->data,sizeof(HomeData));
    if (rc) return rc;
    return f->data.magic==0x5048 && f->data.kind==k && f->data.version==1?DN_OK:DN_FORMAT;
}
static u16 select_home(const char *s)
{
    static const char shop[]="помощник\0что купить?\0что купить\0список покупок\0покажи покупки\0добавь в список покупок\0купи\0купил\0купила\0"
        "добавь дело\0мои дела\0список дел\0сделано\0расход\0потратил\0потратила\0расходы\0сколько я потратил\0сколько я потратила\0сколько потратил\0очисти расходы\0отмени расход\0";
    static const char phone[]=
        "как позвонить\0контакты\0запомни телефон\0телефон\0какой телефон\0покажи телефон\0удали контакт\0"
        "запомни день рождения\0когда день рождения\0день рождения\0"
        "запомни день рождение\0когда день рождение\0день рождение\0";
    static const char day[]="напомни на дату\0завтра в\0напомни завтра в\0напомни сегодня в\0напомни в\0напоминания\0покажи напоминания\0отмени напоминание\0каждый день в\0";
    static const char routine[]="любимая музыка\0запомни любимую музыку\0включи мою любимую музыку\0включи любимую музыку\0подготовь компьютер к работе\0подготовь к работе\0рабочее место\0продолжим вчерашнюю работу\0продолжим работу\0";
    if (phrase_matches(s,shop,1)) return MOD_HOUSE;
    if (phrase_matches(s,phone,1)) return MOD_PEOPLE;
    if (phrase_matches(s,day,1)) return MOD_DAY;
    if (phrase_matches(s,routine,1)) return MOD_ROUTINE;
    u16 n=text_length(s);
    if ((n>10 && tool_word(s+n-10," уже купил")) || (n>11 && tool_word(s+n-11," уже купила"))) return MOD_HOUSE;
    return 0;
}
#include "alias.h"
/* Only operator input reaches this adapter. Prefix rules preserve the argument.
   A question must match the entire phrase, never part of a longer request. */
typedef struct {const char *forms,*verb;u8 prefix;} Form;
static const Form home_forms[]={
    {"покупки\0мои покупки\0покажи список покупок\0покажи мои покупки\0что мне купить\0"
     "что нужно купить\0что надо купить\0что осталось купить\0что ещё купить\0что еще купить\0","список покупок",0},
    {"внеси в список покупок\0запиши в список покупок\0нужно купить\0надо купить\0купить\0купи, пожалуйста,\0","купи",1},
    {"я уже купил\0я уже купила\0уже купил\0уже купила\0я купил\0я купила\0вычеркни из списка покупок\0вычеркни\0","купил",1},
    {"покажи мои дела\0покажи дела\0что надо сделать\0что мне нужно сделать\0что нужно сделать\0"
     "покажи список дел\0какие у меня дела\0что у меня в планах\0","мои дела",0},
    {"запиши дело\0добавь задачу\0внеси в список дел\0добавь в список дел\0","добавь дело",1},
    {"выполнено\0заверши дело\0дело сделано\0выполнил дело\0","сделано",1},
    {"мои контакты\0покажи контакты\0покажи мои контакты\0телефонная книга\0список контактов\0","контакты",0},
    {"какой номер у\0номер телефона\0номер\0напомни телефон\0какой телефон у\0телефон у\0","телефон",1},
    {"запомни номер телефона\0запомни номер\0запиши номер телефона\0запиши номер\0запиши телефон\0сохрани телефон\0","запомни телефон",1},
    {"запиши день рождения\0запиши день рождение\0сохрани день рождения\0","запомни день рождения",1},
    {"запиши расход\0добавь расход\0","расход",1},
    {"покажи мои расходы\0покажи расходы\0мои расходы\0мои траты\0сколько потрачено\0сколько денег ушло\0","расходы",2},
    {"мои напоминания\0какие у меня напоминания\0список напоминаний\0покажи мои напоминания\0","напоминания",0},
    {"напомни мне завтра в\0","напомни завтра в",1},
    {"напомни мне сегодня в\0","напомни сегодня в",1},
    {"напомни мне в\0","напомни в",1},
    {"аргон время по сети\0аргон время из сети\0","запусти аргон время по сети",0},
};
/* Dispatch by a constrained head. Do not interpret notes, rules, file names or
   the contents of learned skills as a new request. */
static u16 semantic(const char *s)
{
    if (phrase_matches(s,"научи помощника\0забудь слово помощника\0слова помощника\0я заплатил\0я заплатила\0я потратил\0я потратила\0",1) ||
        (tool_arg(s,"помощник") && !tool_word(s,"помощник"))) return SEM_HOME;
    const char *remind=tool_arg(s,"напомни");
    if (remind) {
        /* Information requests still belong to the old read-only resolver. */
        const char *subject=tool_arg(remind,"мне");
        if (!subject) subject=remind;
        if (phrase_matches(subject,"телефон\0как\0кто\0что\0сколько\0какое\0какие\0который\0"
            "точное время\0текущее время\0время\0часы\0имя\0",1)) return 0;
        return SEM_TIME;
    }
    if (phrase_matches(s,"завтра\0сегодня\0послезавтра\0через\0в полдень\0после работы\0"
        "я заканчиваю работу\0запомни конец работы\0запомни что я заканчиваю работу\0"
        "во сколько я заканчиваю работу\0забудь время окончания работы\0",1)) return SEM_TIME;
    const char *v=tool_arg(s,"в");
    if (v && ((*v>='0' && *v<='9') || phrase_matches(v,"понедельник\0вторник\0среду\0четверг\0пятницу\0субботу\0воскресенье\0",1))) return SEM_TIME;
    if (phrase_matches(s,"закончилось\0закончилась\0закончились\0закончился\0кончился\0кончилось\0кончились\0кончилась\0"
        "дома\0у нас\0в магазине\0в список\0надо\0нужно\0не забыть\0купить бы\0"
        "что ещё надо\0что еще надо\0что взять\0что осталось сделать\0что мне надо\0какие дела\0"
        "запиши задачу\0запиши в дела\0запиши что\0добавь в дела\0заплатил\0заплатила\0отдал\0отдала\0"
        "за\0на\0потратил на\0потратила на\0сколько ушло\0сколько денег потрачено\0",1)
        || tool_word(s,"добавь в список покупок") || tool_word(s,"купи") || tool_word(s,"добавь дело"))
        return SEM_HOME;
    /* Preserve an object's full text, even when its head is several words. */
    const char *tail=s;
    const char *prev=s;
    for (const char *t=s;*t;t++) if (*t==' ') {prev=tail;tail=t+1;}
    if (tail!=s && phrase_matches(tail,"закончился\0закончилась\0закончилось\0закончились\0кончился\0кончилось\0кончилась\0кончились\0",0)
        && !phrase_matches(prev,"не\0",1) && !phrase_matches(s,extension_words,1) && !select_home(s))
        return SEM_HOME;
    /* An expense can also begin with its subject. */
    const char *p=s;
    while (*p && *p!=' ') p++;
    if (*p && phrase_matches(p+1,"закончился\0закончилась\0закончилось\0закончились\0кончился\0кончилось\0кончилась\0кончились\0обошелся\0обошёлся\0обошлась\0",1))
        return SEM_HOME;
    return 0;
}

static u16 route(Rewrite *r)
{
    const char *s=r->input;
    u16 n=text_length(s);
    char tmp[LINE_MAX+1];
    if (n && s[n-1]=='?') {
        memcpy(tmp,s,n-1);tmp[--n]=0;s=tmp;
    }
    if (dialog_status()==dialog_ready &&
        phrase_matches(s,"тест озу\0проверь озу\0проверка озу\0тест памяти\0проверь память\0"
                         "проверь оперативную память\0тест оперативной памяти\0ram test\0memtest\0",0)) {
        ram_test_start();
        return DN_DONE;
    }
    /* Same exclusive, manual entry as a confirmed P_DISK. No disk
       operation is carried across the boundary, even with voice input. */
    if (dialog_status()==dialog_ready && phrase_matches(s,
        "дисковая утилита\0запусти дисковую утилиту\0открой дисковую утилиту\0",0)) {
        disk_active=1;
        return DN_DONE;
    }
    if (dialog_status()==dialog_ready && phrase_matches(s,
        "разбей диск\0раздели диск\0разметь диск\0разбей cf\0раздели cf\0разметка cf\0"
        "покажи разделы\0создай раздел\0форматируй\0отформатируй\0форматирование\0"
        "разбить cf\0разбить диск\0разбей карту\0раздели карту\0проверка диска\0"
        "проверить диск\0проверить дискету\0исправь диск\0восстанови дискету\0"
        "формат диска\0формат дискеты\0разделы cf\0создай образ дискеты\0"
        "проверь cf\0проверь fd0\0проверь fd1\0проверь поверхность\0"
        "форматировать\0format\0проверь диск\0проверь дискету\0сделай загрузочную дискету\0",1)) {
        ui_line("Открыть дисковую утилиту? Да или нет.");
        ui_line("Носитель и действие выберите вручную.");
        begin_confirmation(P_DISK,0);
        return DN_DONE;
    }
    if (tool_word(s,"напомни что купить")) {
        text_copy(r->output,"список покупок",LINE_MAX+1);return DN_OK;
    }
    if (phrase_matches(s,"я купил\0я купила\0",1)) {
        for (const char *p=s;*p;p++) if (*p==' ' && tool_arg(p+1,"за")) {
            ui_line("Расход или покупка? Уточните команду.");
            ui_line("Расход 75 хлеб / Купил хлеб");
            return DN_DONE;
        }
    }
    if (phrase_matches(s,"вчера потратил\0вчера потратила\0вчера заплатил\0вчера заплатила\0",1)) {
        ui_line("Можно записать расход только за сегодня.");
        return DN_DONE;
    }
    u16 sem=semantic(s);
    if (sem) return sem;
    for (u8 i=0;i<sizeof(home_forms)/sizeof(Form);i++) {
        const Form *f=home_forms+i;
        const char *tail=phrase_matches(s,f->forms,f->prefix);
        if (tail && (*tail || f->prefix!=1))
            return emit(r->output,f->verb,tail)?DN_OK:DN_TEXT_LIMIT;
    }
    const char *item=tool_arg(s,"добавь");
    const char *suffix=" в список покупок";
    if (!item) {item=tool_arg(s,"убери");suffix=" из списка покупок";}
    u16 k=text_length(suffix);
    if (item && text_length(item)>k && tool_word(s+n-k,suffix)) {
        if (s!=tmp) memcpy(tmp,s,n);
        tmp[n-k]=0;
        return emit(r->output,lower(*s)=='д'?"купи":"купил",tmp+(item-s))?DN_OK:DN_TEXT_LIMIT;
    }
    /* Text in notes, rules, knowledge and lessons is literal, including '?' */
    if (phrase_matches(r->input,extension_words,1)) {
        text_copy(r->output,r->input,LINE_MAX+1);
        return DN_OK;
    }
    if (select_home(s)) {
        text_copy(r->output,s,LINE_MAX+1);
        return DN_OK;
    }
    return DN_UNHANDLED;
}

u16 module_main(u16 op,void *arg)
{
    if (op==PERSON_ROUTE) return route(arg);
    if (op==PERSON_MATCH)
        return phrase_matches(arg,extension_words,1) || select_home(arg)?DN_DONE:DN_UNHANDLED;
    if (op==PERSON_SELECT) return select_home(((PhraseInput *)arg)->line);
    if (op==PERSON_BOOT) {
        u16 rc=module_call(MOD_DAY,PERSON_BOOT,0);
        if (rc) ui_line("Проверьте файл напоминаний.");
        if (!alarm_state.personal) module_drop(MOD_DAY);
        return rc;
    }
    return storage(arg,op==PERSON_SAVE);
}
