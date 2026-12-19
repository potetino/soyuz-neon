/* A thin window over the streaming compiler. Keep only the current sector,
   up to eight source names and the last diagnostic in the UI bank. */
#include "compiler.h"
#include "v2_file.h"
#include "tools_ui.h"
#include "window.h"
#include "../sdk/ncc.h"

#define IO abi_mailbox.buffer.bytes
static Block sector;
static char files[8][NAME_CAP], message[61], details[61];
static u8 count, focus;
static const char *const problems[]={
    "", "Синтаксис. Проверьте скобки и точку с запятой.",
    "Имя до 8 латинских букв, цифр или знаков _.",
    "Неизвестное имя.", "Переменная уже объявлена.",
    "Допустимы целые константы от 0 до 32767.",
    "Программа больше 7936 байт.", "Проверьте поля пакета // @.",
    "Слишком много переменных или уровней.",
    "Нужны return и закрывающая скобка }.",
    "Неизвестная команда процессора.",
    "В строке больше 96 знаков.", "Недопустимый символ.",
    "Проверьте блок и return в конце функции."
};

static void add(char *dst,const char *s)
{
    u8 at=text_length(dst);
    text_copy(dst+at,s,61-at);
}
static void decimal(char *dst,u16 n)
{
    char digits[6];
    u8 i=5;
    digits[i]=0;
    do { digits[--i]='0'+n%10; n/=10; } while(n);
    add(dst,digits+i);
}
static u16 sources(u16 *id)
{
    VolumeRequest r;
    u16 status=volume_call(V2_MOUNT,0);
    if (!status) status=v2_named(0,"USER",V2_FIND,&r);
    if (!status) status=v2_named(r.id,"SRC",V2_FIND,&r);
    if (!status && r.kind!=V2_DIRECTORY) status=DN_FORMAT;
    if (!status) *id=r.id;
    return status;
}
static u16 page,selected;
static u8 more;
static u16 list(void)
{
    VolumeRequest r={0};
    count=focus=more=0;
    u16 status=sources(&r.parent);
    if (status) return status;
    u16 skip=selected ? 0 : page*8;
    if (selected) page=0;
    while (!(status=volume_call(V2_NEXT,&r))) {
        u8 n=text_length(r.name);
        if (r.kind!=V2_FILE || n<3 || !text_equal(r.name+n-2,".C")) continue;
        if (skip) { --skip; continue; }
        if (count==8) {
            if (!selected) { more=1; break; }
            count=0; ++page;
        }
        if (r.id==selected) { focus=count; selected=0; }
        text_copy(files[count++],r.name,NAME_CAP);
    }
    selected=0;
    return status==DN_MISSING ? DN_OK : status;
}
static u16 switch_page(i16 delta)
{
    if ((!more && delta>0) || (!page && delta<0)) return DN_BUSY;
    page=delta ? page+delta : 0;
    message[0]=details[0]=0;
    u16 status=list();
    return status ? status : DN_BUSY;
}
static u16 feed(Compilation *job,u8 n)
{
    IO[n]=0;
    ++job->line;
    job->error=module_call(MOD_NCMETA,CC_LINE,job);
    if (!job->error) job->error=module_call(MOD_NCC,CC_LINE,job);
    while (!job->error && job->more) {
        job->error=module_call(MOD_NCMETA,CC_HEADER,job);
        if (!job->error) job->error=module_call(MOD_NCC,CC_LINE,job);
    }
    keyboard_sample();
    return job->error;
}
static u16 translate(VolumeRequest *src,Compilation *job)
{
    if (src->kind!=V2_FILE || src->bytes>4096) return DN_TEXT_LIMIT;
    job->error=module_call(MOD_NCMETA,CC_INIT,job);
    if (!job->error) job->error=module_call(MOD_NCC,CC_INIT,job);
    if (job->error) return DN_FORMAT;
    u16 crc=CRC_START;
    u8 used=0,cr=0;
    /* Reserve a line across sector boundaries. Never pass an address inside
       one UR6 overlay to another, even when a line falls within one sector. */
    char line[NC_LINE+1];
    for (u16 at=0;at<src->bytes;at+=512) {
        src->offset=at; src->buffer=IO; src->count=512;
        u16 status=volume_call(V2_READ,src);
        if (status) return status;
        memcpy(&sector,IO,src->count);
        crc=crc16(crc,&sector,src->count);
        for (u16 i=0;i<src->count;++i) {
            u8 c=sector.bytes[i];
            if (c=='\n' && cr) { cr=0; continue; }
            cr=c=='\r';
            if (c=='\n' || cr) {
                memcpy(IO,line,used);
                if (feed(job,used)) return DN_FORMAT;
                used=0;
            } else {
                if (!c || used==NC_LINE) {
                    ++job->line; job->error=c ? LINE_LONG : BAD_CHAR; return DN_FORMAT;
                }
                line[used++]=c;
            }
        }
    }
    if (crc!=src->crc) return DN_CRC;
    if (used) { memcpy(IO,line,used); if (feed(job,used)) return DN_FORMAT; }
    job->error=module_call(MOD_NCC,CC_END,job);
    return job->error ? DN_FORMAT : DN_OK;
}

enum Action { CHECK, BUILD, REBUILD, EDIT, CREATE, MANUAL };
static u16 action(u8 op,const char *name,WindowEvent *e)
{
    message[0]=details[0]=0;
    if (op==MANUAL && !name) name="GUIDE";
    if (!name || !*name) {
        if (op==CREATE) return DN_INVALID;
        if (!count) return DN_MISSING;
        name=files[focus];
    }
    char file[NAME_CAP];
    const char *tail=tool_name(name,file);
    if (!tail || *tail) return DN_INVALID;
    u8 len=text_length(file);
    u8 header=len>=3 && text_equal(file+len-2,".H");
    if (header && op!=CREATE && op!=EDIT) return DN_INVALID;
    if (header || (len>=3 && text_equal(file+len-2,".C"))) file[len-=2]=0;
    if (!id_size(file)) return DN_NAME_LIMIT;
    Compilation job={0};
    text_copy(job.id,file,sizeof(job.id));
    text_copy(file+len,op==MANUAL ? ".TXT" : header ? ".H" : ".C",5);
    u16 folder;
    VolumeRequest r;
    u16 status=sources(&folder);
    if (!status && op==CREATE) {
        /* The new source has no fixed alias. Distinct project names remain
           independently launchable even before the user edits the template. */
        static const char code[]="#include \"neon.h\"\n"
            "int main(void) {\n"
            "    int x = 5;\n"
            "    __asm__ volatile (\"inc %0\" : \"+r\"(x));\n"
            "    neon_print(\"Получилось \");\n"
            "    neon_number(x);\n"
            "    return 0;\n"
            "}\n";
        static const char sample[]="#define LIMIT 5\n";
        u16 bytes=header ? sizeof(sample)-1 : sizeof(code)-1;
        memcpy(IO,header ? sample : code,bytes);
        status=v2_store(folder,file,IO,bytes,0);
    }
    if (!status) status=v2_named(folder,file,V2_FIND,&r);
    if (status) return status;
    if (op==EDIT || op==CREATE || op==MANUAL) {
        if (op!=MANUAL) selected=r.id;
        e->file=(WindowFile){.device=PRIMARY,.id=r.id,.parent=folder,.view=op==MANUAL};
        e->next=WINDOW_TEXT;
        return DN_OK;
    }
    status=bank_claim(NCC_OWNER,1,&job.output);
    if (status) return status;
    job.folder=folder;
    status=translate(&r,&job);
    if (!status && op!=CHECK)
        status=package_call(op==REBUILD ? PKG_REBUILD : PKG_BUILD,&job);
    bank_release(NCC_OWNER,&job.output);
    module_drop(MOD_NCC);
    module_drop(MOD_NCMETA);
    if (job.error) {
        add(message,file); add(message,"   Строка "); decimal(message,job.line);
        add(details,job.error<=BAD_BRACE ? problems[job.error] : "Ошибка компилятора.");
    } else if (status==DN_EXISTS) {
        add(message,"Пакет уже есть. Для замены введите");
        add(details,"Пересобери "); add(details,job.id);
    } else if (status) return status;
    else {
        if (op==CHECK) add(message,"Проверено без записи   ");
        else add(message,"Собрано   /DOWNLOAD/");
        add(message,job.id); add(message,"   "); decimal(message,job.bytes); add(message," байт DNX");
        add(details,op==CHECK ? "Собери " : "Выйдите и введите   Установи программу ");
        add(details,job.id);
    }
    return DN_BUSY;
}
static void draw(void)
{
    section(2," ИСХОДНЫЕ ФАЙЛЫ      /USER/SRC         Н1806ВМ2");
    window_row(3,"     Си и ассемблер             Действие",UI_REPLY,-1);
    for (u8 i=0;i<8;++i) {
        char line[61]="     ";
        if (i<count) {
            line[1]=focus==i ? '>' : ' ';
            line[3]='1'+i;
            add(line,files[i]);
        }
        if (i<6) {
            static const char *const keys[]={"Проверь INFO","Собери GRAPH","Исходник NOTES","Создай HELLO","Руководство","Обнови список"};
            u8 n=text_length(line);
            while (n<32) line[n++]=' ';
            line[n]=0; add(line,keys[i]);
        }
        window_row(i+4,line,i<count && focus==i ? UI_QUESTION : UI_REPLY,-1);
    }
    window_row(12,more || page ? " < Назад       Страницы по 8 файлов        Дальше >" : "",UI_COMMAND,-1);
    section(13," ПЕРВАЯ ПРОГРАММА    /    команды по порядку");
    window_row(15," 1   Собери INFO             Создать пакет в DOWNLOAD",UI_REPLY,-1);
    window_row(16," 2   Выход                   Вернуться в диалог",UI_REPLY,-1);
    window_row(17," 3   Установи программу INFO Добавить в APPS",UI_REPLY,-1);
    window_row(18," 4   Запусти программу INFO  Прочитать параметры ПК",UI_REPLY,-1);
    window_row(20," Сборка и установка разделены. Проверяйте источник DNX.",UI_REPLY,-1);
    section(22," Стрелки   ВК собрать   1-8 открыть код   АР2 выйти");
    window_row(23,message,UI_QUESTION,-1);
    window_row(24,details,UI_COMMAND,-1);
}
static void guide(void)
{
    static const char *const lines[]={
        " СПРАВКА   /   Неон Си 2.0", " PANEL   окно и звук    LOOPS   функции и for", " ИСХОДНЫЙ ТЕКСТ",
        " Файлы .C в /USER/SRC, кодировка CP866.",
        " Исходник GRAPH        Открыть пример в редакторе",
        " Проверь GRAPH         Компиляция без записи",
        " Собери GRAPH          Создать /DOWNLOAD/GRAPH",
        " Пересобери GRAPH      Заменить пакет в DOWNLOAD",
        " Дальше / Назад        Страницы исходных файлов",
        " Создай HELLO          Новый пример в редакторе", " Руководство           Открыть GUIDE.TXT",
        " УСТАНОВКА    /    выйдите из компилятора",
        " Установи программу GRAPH     Зарегистрировать",
        " Запусти программу квадраты   Запустить по синониму",
        " Сними регистрацию GRAPH      Отключить команды", "",
        " ЯЗЫК    /    одна инструкция в строке",
        " int main(void) {     // начало программы",
        "     int x = 7;",
        "     neon_number(x * x);",
        "     return 0;",
        " }", " DATA.C   Массив и структура. Исходник NUMBERS.H", " Версия для Неона принимает исходник до 4096 байт.",
        " Руководство   Основы     Библиотека   Банки и АРГОН", " ВК или АР2   Вернуться"};
    for (u8 i=0;i<26;++i) window_row(i,lines[i],i==0 || i==2 || i==11 || i==16 || i==25 ? UI_COMMAND : UI_REPLY,-1);
}
u16 module_main(u16 op,void *arg)
{
    if (op==STUDIO_HELP) { guide(); return DN_OK; }
    if (op==WIN_OPEN || op==WIN_RESUME) { message[0]=details[0]=0; return list(); }
    if (op==WIN_DRAW) { draw(); return DN_OK; }
    if (op==WIN_APP_LINE) {
        const WindowLine *in=arg;
        const char *s=in->line;
        static const char *const verbs[]={"проверь","собери","пересобери","исходник","check","build","rebuild","source","проверить","скомпилируй","замени пакет","редактируй"};
        for (u8 i=0;i<12;++i) {
            const char *a=tool_arg(s,verbs[i]);
            if (a) return action(i%4,a,in->event);
        }
        const char *name=tool_arg(s,"создай");
        if (!name) name=tool_arg(s,"create");
        if (name) return action(CREATE,name,in->event);
        if (tool_word(s,"библиотека")) return action(MANUAL,"LIBRARY",in->event);
        if (tool_word(s,"руководство") || tool_word(s,"guide"))
            return action(MANUAL,0,in->event);
        if (tool_word(s,"список") || tool_word(s,"обнови список")) return switch_page(0);
        if (tool_word(s,"дальше") || tool_word(s,"next")) return switch_page(1);
        if (tool_word(s,"назад") || tool_word(s,"back")) return switch_page(-1);
        return DN_UNHANDLED;
    }
    if (op==WIN_EVENT) {
        WindowEvent *e=arg;
        if (e->key==KEY_ESCAPE) return DN_DONE;
        if (e->key==KEY_LEFT || e->key==KEY_RIGHT) return switch_page(e->key==KEY_RIGHT ? 1 : -1);
        if ((e->button&040) && e->row==12) return switch_page(e->col>30 ? 1 : -1);
        if (e->key==KEY_DOWN && focus+1<count) ++focus;
        else if (e->key==KEY_UP && focus) --focus;
        else if (e->key==KEY_ENTER) return action(BUILD,0,e);
        else if (e->key>='1' && e->key<'1'+count) {
            focus=e->key-'1';
            return action(EDIT,0,e);
        } else if ((e->button&040) && e->row>=4 && e->row<4+count) {
            focus=e->row-4;
            return action(EDIT,0,e);
        } else return DN_OK;
        return DN_BUSY;
    }
    return DN_OK;
}
