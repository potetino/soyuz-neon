#include "personal.h"
#include "calendar.h"

static HomeFile draft;
typedef struct { char item[12][40]; } List;
typedef struct { u16 date,amount; char what[26]; } Expense;
_Static_assert(sizeof(Expense)*16<=480,"cash");
static const char *after(const char *s)
{
    while (*s && *s!=' ') s++;
    while (*s==' ') s++;
    return s;
}
static u16 lists(const char *s,u8 todo)
{
    u16 rc=person_load(todo?TODO:SHOP,&draft);
    if (rc) return rc;
    List *l=(void*)draft.data.bytes;
    const char *name=tool_arg(s,todo?"добавь дело":"добавь в список покупок");
    if (!name && !todo) name=tool_arg(s,"купи");
    u8 add=!!name;
    if (!name) name=tool_arg(s,todo?"сделано":"купил");
    if (!todo && !name) name=tool_arg(s,"купила");
    char part[40];
    if (!todo && !name) {
        u16 n=text_length(s);
        u8 trim=n>10 && tool_word(s+n-10," уже купил")?10:
                n>11 && tool_word(s+n-11," уже купила")?11:0;
        if (trim) {
            if (n-trim>=sizeof(part)) {ui_line("Сократите текст записи.");return DN_OK;}
            memcpy(part,s,n-trim); part[n-trim]=0; name=part;
        }
    }
    if (name && (!*name || text_length(name)>=40)) {ui_line("Введите от 1 до 39 символов.");return DN_OK;}
    if (!name && !(todo?(tool_word(s,"мои дела")||tool_word(s,"список дел")):
          (tool_word(s,"список покупок")||tool_word(s,"покажи покупки")||
           tool_word(s,"что купить")||tool_word(s,"что купить в магазине")))) return DN_INVALID;
    u8 slot=12,found=12,n=0;
    for (u8 i=0;i<12;i++) {
        char *item=l->item[i];
        if (!field(item,40)) return DN_FORMAT;
        if (!*item) { if (slot==12) slot=i; continue; }
        if (name && same(name,item)) found=i;
        ++n;
    }
    if (!name) {
        ui_line(todo?"Мои дела":"Список покупок");
        if (!n) ui_line("Список пуст.");
        for (u8 i=0;i<12;i++) if (*l->item[i]) { ui_text("  - "); ui_line(l->item[i]); }
        return DN_OK;
    }
    if (add) {
        for (const char *part=name;*part;part=after(part)) {
            if (tool_arg(part,"или") || tool_arg(part,"либо")) {
                ui_line("Что именно добавить? Укажите один вариант.");return DN_OK;
            }
        }
        if (found!=12) { ui_line("Уже есть в списке."); return DN_OK; }
        if (slot==12) return DN_FULL;
        text_copy(l->item[slot],name,40);
        ui_text(todo?"Добавить дело: ":"Купить: ");
    } else {
        if (found==12) { ui_line("Такого пункта нет."); return DN_OK; }
        memset(l->item[found],0,40);
        ui_text("Вычеркнуть: ");
    }
    ui_line(name);
    return question();
}
static u8 currency(const char *arg)
{
    return tool_arg(arg,"рублей") || tool_arg(arg,"рубля") || tool_arg(arg,"рубль") ||
           tool_arg(arg,"руб.") || tool_arg(arg,"руб");
}
static u16 expenses(const char *s)
{
    u16 rc=person_load(CASH,&draft);
    if (rc) return rc;
    Expense *e=(void*)draft.data.bytes;
    u8 used=0;
    for (u8 i=0;i<16;i++) {
        if (!e[i].amount) continue;
        if (i!=used || e[i].date>36524 || !field(e[i].what,26)) return DN_FORMAT;
        used++;
    }
    if (tool_word(s,"очисти расходы")) {
        if (!used) {ui_line("Журнал пуст.");return DN_OK;}
        ui_text("Удалить все расходы? Записей: ");ui_number(used);ui_put('\n');
        memset(e,0,sizeof(draft.data.bytes));
        return question();
    }
    if (tool_word(s,"отмени расход")) {
        if (!used) return DN_MISSING;
        --used;
        ui_text("Отменить последний расход: "); ui_number(e[used].amount);
        ui_text(" руб. "); ui_line(e[used].what);
        memset(e+used,0,sizeof(*e));
        return question();
    }
    if (clock_date>36524) return need_date();
    const char *arg=tool_arg(s,"расход");
    if (!arg) arg=tool_arg(s,"потратил");
    if (!arg) arg=tool_arg(s,"потратила");
    if (arg) {
        char number[6],what[26];
        const char *reason=tool_arg(arg,"на");
        if (reason) {
            const char *pos=reason;
            while (*pos && (*pos<'0'||*pos>'9')) pos=after(pos);
            if (!*pos || pos<=reason+1 || pos-reason>26) return DN_INVALID;
            memcpy(what,reason,pos-reason-1);
            what[pos-reason-1]=0;
            arg=pos;
        }
        u8 i=0;
        while (arg[i] && arg[i]!=' ' && i<5) {number[i]=arg[i];i++;}
        number[i]=0;
        u16 amount=decimal(number);
        if (!amount || (arg[i] && arg[i]!=' ')) return DN_INVALID;
        arg=after(arg);
        if (currency(arg)) arg=after(arg);
        if (reason) {
            if (*arg) return DN_INVALID;
            arg=what;
        } else if (tool_arg(arg,"на")) arg=after(arg);
        if (text_length(arg)>25) {ui_line("Сократите текст записи.");return DN_OK;}
        if (used==16) { ui_line("Журнал заполнен. Сделайте копию. «Очисти расходы»"); return DN_FULL; }
        e[used].date=clock_date; e[used].amount=amount;
        text_copy(e[used].what,arg,26);
        ui_text("Записать расход: "); ui_number(amount); ui_text(" руб. "); ui_line(arg);
        return question();
    }
    arg=tool_arg(s,"расходы");
    if (!arg) arg=tool_arg(s,"сколько я потратил");
    if (!arg) arg=tool_arg(s,"сколько я потратила");
    if (!arg) arg=tool_arg(s,"сколько потратил");
    if (!arg) return DN_INVALID;
    u16 days=!*arg?65535:tool_word(arg,"за неделю")?7:tool_word(arg,"сегодня")||
        tool_word(arg,"за сегодня")?1:0;
    if (!days) return DN_INVALID;
    ui_line(days==7?"За 7 дней, включая сегодня":days==1?"Расходы за сегодня":"Журнал расходов");
    u32 total=0;
    for (u8 i=0;i<used;i++) {
        if (days!=65535 && (e[i].date>clock_date || clock_date-e[i].date>=days)) continue;
        ui_number(e[i].amount); ui_text(" руб. "); ui_line(e[i].what);
        total+=e[i].amount;
    }
    ui_text("Итого: "); tool_number(total); ui_line(" руб.");
    return DN_OK;
}
u16 module_main(u16 op,void *arg)
{
    if (op==PLAN_CLOCK) {
        u16 rc=person_save(&draft);
        if (!rc) ui_line(draft.data.kind==CASH?"Журнал обновлён.":"Список обновлён.");
        return rc;
    }
    const char *line=((PhraseInput*)arg)->line;
    char s[LINE_MAX+1];
    text_copy(s,line,sizeof(s));
    u8 n=text_length(s);
    if (n && s[n-1]=='?') s[n-1]=0;
    if (tool_word(s,"помощник")) {
        ui_line("Покупки     Купи молоко / Что купить? / Молоко уже купил");
        ui_line("Дела        Добавь дело Полить цветы / Мои дела");
        ui_line("Деньги      Расход 250 хлеб / Сколько я потратил за неделю?");
        ui_line("Контакты    Запомни телефон Анны 12345 / Телефон Анны");
        ui_line("Даты        Запомни день рождения Анны 15 марта");
        ui_line("Время       Напомни завтра в 18:00 позвонить маме");
        ui_line("Повтор      Каждый день в 8 утра включай музыку");
        ui_line("Музыка      Любимая музыка CREEP.MID / Включи любимую музыку");
        ui_line("Работа      Рабочее место / Подготовь компьютер к работе");
        ui_line("Вопросы     Заплатил за хлеб / Напомни позвонить маме");
        ui_line("Привычки    Объясни после работы");
        ui_line("Обучение    Объясни слова помощника");
        ui_line("Подробнее   Объясни покупки / Объясни напоминания");
        return DN_OK;
    }
    if (phrase_matches(s,"расход\0расходы\0потратил\0потратила\0очисти расходы\0отмени расход\0сколько\0",1))
        return expenses(s);
    return lists(s,!!phrase_matches(s,"добавь дело\0сделано\0список дел\0мои дела\0",1));
}
