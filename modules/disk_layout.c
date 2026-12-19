#include "disk_paint.h"
static const char *const actions[]={
 "Проверка DNFS v2","Разделы CF","Создание образа","Восстановление","Исправление копий",
 "Форматирование","Проверка поверхности","Копирование FD0 на FD1","Загрузочная дискета",
 "","Запись разделов","","","","","Проверка схемы","Форматирование тома"};
static const char *const details[]={
 "Проверить каталоги, файлы и контрольные суммы?",
 "Открыть редактор разметки без записи?",
 "Сохранить все 1600 секторов на системный диск?",
 "Заменить всё содержимое дискеты из образа?",
 "Восстановить повреждённые копии метаданных?",
 "Создать пустой том DNFS v2 на этой дискете?",
 "Прочитать все 1600 секторов без изменений?",
 "Стереть данные FD1 и перенести на неё FD0?",
 "Заменить сектор 0 загрузчиком системы с CF?",
 "","Изменить границу C и создать новые пустые тома?","","","","","Проверить схему размещения томов?",
 "Создать пустой том DNFS v2 вместо выбранного?"};
static const char *const target[]={"Системный диск   /   IDE/CF","Дискета 0   /   FD0","Дискета 1   /   FD1"};
static const char *const drive[]={"C","D","E","F"};
static const u8 colors[]={MINT,BLUE,GOLD,VIOLET};
static void plan(void)
{
    u32 size=d->total>>11;
    if(!d->partial){
        label(15,42,d->installed?"РАЗМЕТКА CF":"ТЕКУЩАЯ СХЕМА",DIM);
        box(15,58,386,21,JADE);
        label(23,65,d->installed?"Диски   /   DNFS v2":"Система   /   DNFS v2",MINT);
        number(361,65,size,WHITE);label(367,65,"МиБ",WHITE);
        label(15,87,"Первые 512 КиБ отведены под загрузку и модули.",PALE);
        label(15,105,"ЧИСЛО ТОМОВ",DIM);label(222,105,"РАЗМЕР ВЫБРАННОГО ТОМА",DIM);
    }else if(d->partial==RESIZE || d->partial==SELECT_VOL){
        if(d->partial==RESIZE)box(15,142,386,56,INK);
        box(263,120,100,21,d->installed?BG:INK);
    }
    if(!d->installed && d->partial!=SELECT_VOL){
        for(u8 i=0;i<3;i++){
            u16 x=15+66*i;
            if(!d->partial||i==d->old||i==d->focus)button(i,x,120,62,i==0?"2 тома":i==1?"3 тома":"4 тома",MINT);
            if(i+2==d->parts)box(x,142,62,2,GOLD);
        }
        if(!d->partial||d->old==3||d->focus==3)button(3,222,120,34,"-",GOLD);
        if(!d->partial||d->old==4||d->focus==4)button(4,367,120,34,"+",GOLD);
    }else if(!d->partial){
        box(15,120,386,21,BG);
        label(23,127,"Разметка сохранена",PALE);
    }
    u8 sel=d->selected;
    if(d->partial!=FOCUS){
        label(266,127,drive[sel],colors[sel]);number(328,127,d->units[sel],WHITE);
        label(334,127,"МиБ",WHITE);
        if(d->partial==SELECT_VOL){
            box(15,175,386,2,INK);
            box(d->edge[sel],175,d->edge[sel+1]-d->edge[sel],2,WHITE);
        }else{
            u32 all=0;d->edge[0]=15;
            for(u8 i=0;i<d->parts;i++){
                u16 x=d->edge[i];
                all+=d->units[i];
                d->edge[i+1]=15+386*all/size;
                u16 w=d->edge[i+1]-x;
                if(w>1)box(x,151,w-1,22,colors[i]);
                if(w>8)center(x,158,w,drive[i],INK);
                if(i==sel)box(x,175,w,2,WHITE);
                x=15+i*97;
                label(x,185,drive[i],colors[i]);number(x+53,185,d->units[i],WHITE);
                label(x+59,185,"МиБ",DIM);
            }
        }
    }
    u8 can=disk_active==2&&!d->locked&&(!d->installed||sel);
    if(!d->partial)label(15,207,disk_active!=2?"Запись только при запуске с сервисной дискеты FD0.":
        d->installed?"Для форматирования выберите дополнительный том.":
        "Сервисный режим. Заранее сохраните копию CF.",GOLD);
    if(d->partial!=SELECT_VOL && (!d->partial||d->old==5||d->focus==5))button(5,15,232,184,"Проверить схему",MINT);
    if(d->partial==SELECT_VOL?d->installed:(d->partial!=FOCUS||d->old==6||d->focus==6)){
        button(6,209,232,192,d->installed?"Форматировать том":"Записать разделы",can?ALERT:DIM);
        if(!can)icon(213,234,9,EDGE);
    }
    if(d->partial)return;
    label(15,271,"Выберите том на схеме или стрелками вверх и вниз.",PALE);
    label(15,286,d->installed?"Стрелки Выбор тома    ТАБ Переход    АР2 Назад":"2-4 Тома    -/+ Размер    ТАБ Переход    АР2 Назад",DIM);
}
static void overlay(void)
{
    u8 a=d->action,s=d->stage,c=s==ERASE?ALERT:s==BLOCKED?GOLD:MINT;
    const char *name=s==ERASE?"ПОСЛЕДНЕЕ ПОДТВЕРЖДЕНИЕ":s==BLOCKED?"ЗАЩИТА НОСИТЕЛЯ":
        s==HELP?"РУЧНОЕ УПРАВЛЕНИЕ":s==RESULT?"РЕЗУЛЬТАТ":s==WAITING?"ВЫПОЛНЕНИЕ":"ПОДТВЕРЖДЕНИЕ";
    if(d->partial==FOCUS)goto buttons;
    box(378,73,4,160,INK);box(42,228,336,5,INK);
    box(38,95,340,133,BG);box(38,68,340,27,s==ERASE?WINE:JADE);
    outline(38,68,340,160,c);label(53,78,name,c);
    if(s==HELP){
        label(53,107,"1   Системный диск    2   FD0    3   FD1",WHITE);
        label(53,123,"Стрелки или ТАБ выбирают действие. ВК открывает.",PALE);
        label(53,139,"Левая кнопка выбирает, правая возвращает назад.",PALE);
        label(53,155,"АР2 отменяет выбор. Стирание требует двух ответов.",PALE);
        label(53,171,"Образы дискет хранятся в папке BACKUP на CF.",PALE);
    }else{
        icon(52,101,d->device?11:10,c);
        if(a==D_VOL){label(77,106,"Логический диск",WHITE);label(174,106,drive[d->selected],GOLD);}
        else label(77,106,target[a==D_COPY?2:d->device],WHITE);
        label(53,127,actions[a],c);
        if(s==RESULT){
            label(53,144,d->result,d->status?ALERT:MINT);
            if(a==D_CHECK||a==D_REPAIR){
                label(53,161,"Файлов",DIM);number(136,161,d->files,WHITE);
                label(158,161,"Папок",DIM);number(231,161,d->dirs,WHITE);
                label(248,161,"Повреждено",DIM);number(358,161,d->bad,GOLD);
                if(a==D_REPAIR){label(53,176,"Исправлено",DIM);number(167,176,d->count,MINT);}
            }else if(a==D_APPLY||a==D_VOL){
                label(53,161,d->status?"Проверьте носитель перед продолжением.":"Откройте диски в файловом менеджере.",PALE);
            }else if(a!=D_PLAN){
                label(53,161,"Секторов",DIM);number(149,161,d->count,WHITE);
                if(d->status){label(172,161,"Сектор",DIM);number(248,161,d->sector,GOLD);}
                if(d->bad&&!d->fail_phase){label(53,176,"Ошибок",DIM);number(150,176,d->bad,ALERT);}
            }else if(!d->status)label(53,162,"Файлы помещаются. Запись не выполнялась.",PALE);
        }else if(s==BLOCKED){
            u8 boot=d->device==1 && d->boot;
            label(53,146,boot?"На FD0 есть загрузчик. Стирание запрещено.":d->device?"Включён режим только для чтения.":"Нельзя заменять работающую систему.",GOLD);
            label(53,163,boot?"Для игры выберите «Проверить» или выйдите по АР2.":d->device?"Запись в этом режиме недоступна.":"Используйте отдельную копию образа CF.",PALE);
        }else if(s==WAITING){
            label(53,148,"Не извлекайте носитель и не выключайте ПК.",GOLD);
            box(65,175,286,8,TRACK);
            if(a==D_CHECK||a==D_SURFACE||a==D_IMAGE)label(53,200,"АР2   Прервать проверку или создание образа",DIM);
            return;
        }else{
            label(53,146,s==ERASE?"Подтвердите запись на указанный носитель.":details[a],WHITE);
            const char *note=a==D_IMAGE||a==D_RESTORE?(d->device==1?"/BACKUP/FD0.DSK":"/BACKUP/FD1.DSK"):
               a==D_BOOT?"Загрузчик UFD1 заменит прежний загрузчик.":
               a==D_APPLY?"Сохраните копию CF до записи. Отмены нет.":
               a==D_VOL?"Все файлы выбранного тома будут потеряны.":
               a==D_FORMAT||a==D_COPY?"Все файлы на целевой дискете будут потеряны.":
               a==D_REPAIR?"Только из исправной копии. Сохраните копию CF.":"Данные на носителе не изменятся.";
            label(53,164,note,s==ERASE?ALERT:GOLD);
        }
    }
buttons:
    if(s==ASK||s==ERASE){
        button(0,53,193,134,"Отмена",MINT);
        button(1,196,193,167,s==ERASE?"Да, записать":"Продолжить",c);
    }else button(0,53,193,134,"Назад",MINT);
}
static void preset(u8 count)
{
    u32 size=d->total>>11;
    d->parts=count;d->selected=0;
    for(u8 i=0;i<count;i++)d->units[i]=size/count;
    if(size>=160){
        d->units[0]=count==4?32:64;
        if(count==3)d->units[1]=size-112;
        if(count==4){d->units[1]=32;d->units[2]=size-121;}
    }
    for(u8 i=0;i<count-1;i++)size-=d->units[i];
    d->units[count-1]=size;
}
u16 module_main(u16 op,void *arg)
{
    d=arg;
    if(op==LAYOUT_INIT){
        d->installed=0;
        if(module_call(MOD_DISK_PART,PART_LAYOUT,d))preset(2);
        return DN_OK;
    }
    if(op==LAYOUT_KEY){
        if(d->installed)return DN_READ_ONLY;
        if(d->focus<=2)preset(2+d->focus);
        else{
            u8 i=d->selected,j=i==d->parts-1?i-1:d->parts-1;
            u32 delta=d->total>=65536UL?8:1;
            if(d->focus==4){u8 t=i;i=j;j=t;}
            if(d->units[i]>delta){d->units[i]-=delta;d->units[j]+=delta;}
        }
        return DN_OK;
    }
    if(op==INSPECT){
        u32 limit=d->units[0]<<11;
        u16 rc=ide_read_lba(V2_BASE,&DB);
        if(rc)return rc;
        if(crc16(CRC_START,&DB,18)!=DB.words[9])return DN_CRC;
        u16 used=DB.words[6];
        if(2+2*DB.words[5]>=limit)return DN_FULL;
        for(u16 n=2;n<2+used*2;n++){
            if((rc=ide_read_lba(V2_BASE+n,&DB)))return rc;
            if(crc16(CRC_START,&DB,36)!=DB.words[18])return DN_CRC;
            if(DB.words[4]==V2_FILE){
                u32 start=DB.words[6]+((u32)DB.words[7]<<16);
                u32 size=DB.words[8]+((u32)DB.words[9]<<16);
                if(start>limit || (size>>9)+!!(size&511)>limit-start)return DN_FULL;
            }
        }
        return DN_OK;
    }
    if(d->stage==PLAN)plan();
    if(d->stage>PLAN)overlay();
    return DN_OK;
}
