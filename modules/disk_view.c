#include "disk_paint.h"
static const char *const names[]={"Проверить","Разделы CF","Создать образ","Из образа","Исправить","Форматировать","Поверхность","Копия дискеты","Загрузочная"};
static const char *const notes[]={"Чтение без изменений","Схема и размеры","Сохранить копию","Восстановить диск","Сравнить записи","Удаление данных","Чтение всех секторов","С FD0 на FD1","Для запуска с CF"};
static const char *const units[]={"Системный диск","Дискета 0","Дискета 1"};
static const char *const tags[]={"IDE/CF","FD0","FD1"};
static const char *const failure[]={"Готово","Неверный параметр","Ошибка чтения или записи","Носитель не отвечает","Нет носителя","Неизвестный формат","Не совпала контрольная сумма","Файл или папка не найдены","Только чтение","Недостаточно места","Такое имя уже занято","Нужно подтверждение","Носитель заменён","Устройство занято","Операция отменена","Операция недоступна","Готово","Защита от записи"};
static void amount(u16 x,u16 y,u32 sectors)
{
    u32 kib=sectors>>1;
    if(kib<1024){number(x-24,y,kib,PALE);label(x-18,y,"КиБ",PALE);}
    else{
        number(x-36,y,kib>>10,WHITE);
        label(x-36,y,",",PALE);number(x-24,y,((kib&1023)*10)>>10,WHITE);
        label(x-18,y,"МиБ",PALE);
    }
}
static void header(void)
{
    box(0,32,416,231,INK);box(0,0,416,32,BG);box(12,31,392,1,TRACK);
    for(u8 i=0;i<3;i++)for(u8 j=0;j<5;j++)box(19+i*6-j,9+j*3,3,3,i==2?BLUE:MINT);
    label(43,12,d->page==PLAN?"РАЗДЕЛЫ CF":"ДИСКОВАЯ УТИЛИТА",WHITE);
    icon(219,7,12,DIM);label(238,12,disk_active==2?"Сервис":"Вручную",disk_active==2?GOLD:DIM);
    button(9,293,5,35,"?",MINT);
    button(10,333,5,69,d->page==PLAN?"Назад":"Выход",MINT);
    box(0,263,416,37,BG);box(14,263,388,1,TRACK);
}
/* Keep the raw status for a real machine where we have no emulator trace. */
static void fd_failure(u8 saved)
{
    static const char *const phase[]={"","Настройка","Дорожка 0","Переход","Чтение","Запись"};
    static const char hex[]="0123456789ABCDEF";
    char raw[]="ST0/1/2 00 00 00", unit[]="FD0";
    u8 p=saved?d->fail_phase:fd_phase;
    if(!d->device || !p || p>FD_WRITING ||
       (!saved && d->err!=DN_IO && d->err!=DN_NO_MEDIA && d->err!=DN_TIMEOUT))return;
    u8 *st=saved?d->fail_st:fd_result;
    u16 x=saved?53:16,y=saved?176:124;
    unit[2]+=saved?d->fail_unit:fd_unit;
    label(x,y,unit,GOLD);label(x+27,y,phase[p],PALE);
    label(x+100,y,"Сектор",DIM);number(x+165,y,saved?d->fail_sector:fd_block,WHITE);
    if((saved?d->fail_code:d->err)==DN_TIMEOUT)return;
    for(u8 i=0;i<3;i++){
        raw[8+3*i]=hex[st[i]>>4];
        raw[9+3*i]=hex[st[i]&15];
    }
    label(x+183,y,raw,PALE);
}
static void home(void)
{
    if(!d->partial){
        for(u8 i=0;i<3;i++){
            u16 x=14+131*i;
            u8 sel=i==d->device,c=sel?INK:WHITE;
            box(x,40,126,37,sel?MINT:BG);
            icon(x+8,50,i?11:10,sel?INK:DIM);
            label(x+31,48,units[i],c);label(x+31,62,tags[i],sel?JADE:DIM);
            if(sel)icon(x+99,56,13,INK);
            if(d->focus==i)box(x,78,126,2,GOLD);
        }
    }else if(d->partial==FOCUS){
        for(u8 i=0;i<3;i++)if(i==d->focus||i==d->old)
            box(14+131*i,78,126,2,i==d->focus?GOLD:INK);
    }
    if(!d->partial||d->partial==METER){
        if(d->partial)box(14,88,388,44,INK);
    if(d->valid){
        label(16,90,d->boot?"ЗАГРУЗОЧНАЯ   /   DNFS v2":d->device?"ДАННЫЕ   /   DNFS v2":"СИСТЕМА   /   DNFS v2",PALE);
            amount(399,90,d->total+!!d->device);
            if(d->pending)label(16,108,"Подсчёт свободного места...",DIM);
            else{
        u32 used=d->total-d->free+!!d->device;
                u16 bars=(used*55UL)/(d->total+!!d->device);
                for(u8 j=0;j<55;j++)box(16+j*7,104,6,10,j<bars?MINT:TRACK);
                box(16,122,6,6,MINT);label(28,121,"Занято",PALE);amount(136,121,used);
                box(244,122,6,6,TRACK);label(256,121,"Свободно",PALE);amount(388,121,d->free);
            }
        }else{
            label(16,94,d->boot?"Загрузочная дискета":"Состояние носителя",WHITE);
            label(16,111,d->err<=DN_DENIED?failure[d->err]:"Нет данных",GOLD);
            fd_failure(0);
        }
    }
    if(d->partial==METER)return;
    for(u8 i=0;i<6;i++){
        if(d->partial && i+3!=d->old && i+3!=d->focus)continue;
        u16 x=14+197*(i&1),y=141+39*(i>>1);
        u8 a=d->choices[i],on=d->focus==i+3;
        u8 locked=(d->locks>>i)&1;
        if(!d->partial)box(x,y,191,34,BG);
        if(on||d->partial){outline(x,y,191,34,on?GOLD:BG);box(x,y,3,34,on?GOLD:BG);}
        icon(x+10,y+8,a,locked?DIM:on?GOLD:a==D_FORMAT?ALERT:MINT);
        if(d->partial)continue;
        label(x+36,y+7,names[a],locked?DIM:a==D_FORMAT?ALERT:WHITE);
        label(x+36,y+20,locked?(d->device==1&&d->boot?"Загрузчик FD0":"Защищено"):notes[a],DIM);
        if(locked)icon(x+164,y+8,9,DIM);
    }
    if(d->partial)return;
    label(15,271,d->device==1&&d->boot?"FD0 с загрузчиком. Проверка доступна, стирание защищено.":
        d->device?"Сменили образ? Повторно выберите этот дисковод.":"Выберите носитель и нужное действие.",PALE);
    label(15,286,"1-3 Диски   ТАБ Переход   ВК Выбор   АР2 Выход",DIM);
}
u16 module_main(u16 op,void *arg)
{
    (void)op;d=arg;
    {
        if(!d->partial)header();
        else if(d->stage<=PLAN && d->partial!=METER){
            if(d->old==9||d->focus==9)button(9,293,5,35,"?",MINT);
            if(d->old==10||d->focus==10)button(10,333,5,69,d->page==PLAN?"Назад":"Выход",MINT);
        }
        if(d->page==HOME && (!d->partial||d->stage==HOME))home();
    }
    if(d->stage!=HOME){
        if(d->stage==RESULT)text_copy(d->text,d->status<=DN_DENIED?failure[d->status]:"Ошибка операции",sizeof(d->text));
        if(d->stage==RESULT)text_copy(d->result,d->text,sizeof(d->result));
        u16 rc=module_call(MOD_DISK_LAYOUT,op,d);
        if(!rc && d->stage==RESULT && d->fail_phase)fd_failure(1);
        return rc;
    }
    return DN_OK;
}
