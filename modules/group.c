#include "desk.h"
#include "dialogue.h"
#include "native.h"
#include "panel.h"
#include "knowledge.h"
#include "tools_ui.h"
#include "display.h"
#include "voice.h"
#include "coach.h"
#include "alarm.h"

enum { HIDE=1, CLOSE, STOP, REBOOT };
enum { DIRTY=1, MUSIC=2, NET=4, JOBS=8 };
static u8 operation,except,warning,original,prior;
static u16 asked;

static u8 target(const char *s)
{
    if (tool_word(s,"аргона") || tool_word(s,"аргон") || tool_word(s,"argon")) return MOD_ARGON;
    if (tool_word(s,"редактора") || tool_word(s,"редактор") || tool_word(s,"блокнота") ||
        tool_word(s,"текстового редактора")) return MOD_TEXT_WINDOW;
    if (tool_word(s,"проводника") || tool_word(s,"файлового менеджера") ||
        tool_word(s,"файловый менеджер")) return MOD_FILES;
    if (tool_word(s,"калькулятора") || tool_word(s,"калькулятор")) return MOD_CALC;
    if (tool_word(s,"компилятора") || tool_word(s,"компилятора си") ||
        tool_word(s,"неон си")) return MOD_STUDIO;
    if (tool_word(s,"поиска")) return MOD_SEARCH;
    if (tool_word(s,"системных утилит")) return MOD_SYSTEM;
    if (tool_word(s,"менеджера приложений")) return MOD_MANAGER;
    return 0;
}

static u16 parse(const char *line)
{
    char text[LINE_MAX+1];
    u8 n=0;
    for (;*line;line++) {
        if (n==LINE_MAX) return DN_INVALID;
        u8 c=lower(*line);
        if (c==',') c=' ';
        if (c!=' ' || (n && text[n-1]!=' ')) text[n++]=c;
    }
    while (n && (text[n-1]==' ' || text[n-1]=='.' || text[n-1]=='!')) --n;
    text[n]=0;
    const char *s=text;
    const char *p=tool_arg(s,"пожалуйста");
    if (p) s=p;
    const char *request=tool_arg(s,"неон");
    if (phrase_matches(request?request:s,REBOOT_FORMS,0)) {
        operation=REBOOT;
        except=0;
        return DN_OK;
    }
    operation=CLOSE;
    if (!(p=tool_arg(s,"закрой")) && !(p=tool_arg(s,"закрыть")) &&
        !(p=tool_arg(s,"закройте"))) {
        operation=HIDE;
        if (!(p=tool_arg(s,"сверни")) && !(p=tool_arg(s,"свернуть")) &&
            !(p=tool_arg(s,"сверните"))) {
            operation=STOP;
            if (!(p=tool_arg(s,"заверши")) && !(p=tool_arg(s,"завершить")) &&
                !(p=tool_arg(s,"завершите"))) return DN_UNHANDLED;
        }
    }
    s=tool_arg(p,"все");
    if (!s) return DN_UNHANDLED;
    if ((p=tool_arg(s,"окна"))) { if (operation!=HIDE) operation=CLOSE; s=p; }
    else if ((p=tool_arg(s,"программы")) || (p=tool_arg(s,"приложения")) || (p=tool_arg(s,"задачи"))) {
        if (operation!=HIDE) operation=STOP;
        s=p;
    }
    except=0;
    if (!*s || tool_word(s,"пожалуйста")) return DN_OK;
    p=tool_arg(s,"кроме");
    if (operation==HIDE || !p || !(except=target(p))) return DN_INVALID;
    return DN_OK;
}

static void tell(const char *s)
{
    if (window_active && window_active!=WIN_BACKGROUND)
        window_row(WINDOW_MESSAGE,s,UI_QUESTION,-1);
    else ui_line(s);
}

static void cancel(void)
{
    if (prior==WIN_LANGUAGE && window_active==WIN_BACKGROUND && original==window_app)
        window_request(WIN_PICK,(void *)(u16)original);
    tell("Отменено.");
}

/* RT-11's console (PUL.MAC, tdcsr/tdblk) normally installs the handler
   for key 0277. A direct boot does not load that console. PROREG never
   replaces an existing handler. Verify the target before using it. */
static u8 restart_ready(void)
{
    static const u16 desc[]={ROM_RESTART,0,0,02400,0,0,0xffff};
    u16 record[6]={0};
    MMIO16(ROM_PROREG)=(u16)desc;
    __asm__ volatile ("nop" ::: "r0","memory","cc");
    register u16 reg __asm__("r0")=ROM_RESTART;
    __asm__ volatile ("mov %1,*%2\n\tnop" : "+r"(reg)
                      : "r"(record),"i"(ROM_GETRDS) : "memory","cc");
    if ((record[2]&0177400)!=02400 || !record[3]) return 0;
    /* P16CAL resolves handler word 0 through the ROM power-up vector. */
    __asm__ volatile ("mov $0,*%1\n\tnop" : "=r"(reg)
                      : "i"(ROM_MFHLT) : "memory","cc");
    return reg==record[3];
}

/* DNFS v2 permits CF writes only when the drive advertises FLUSH CACHE.
   Check it before discarding any windows, while cancellation is still safe. */
static u16 prepare_restart(void)
{
    u16 lo,hi,features=0;
    u16 status=disk_identify(&lo,&hi,&features);
    if (!status && (features&0xd000)==ATA_FLUSH_VALID) status=ide_sync();
    if (status) {
        tell("Перезагрузка отменена. Проверьте системный диск.");
        return status;
    }
    if (!restart_ready()) {
        tell("ПЗУ не подтвердило команду перезагрузки.");
        return DN_UNSUPPORTED;
    }
    if (voice_active) {
        status=module_call(MOD_VOICE,VOICE_RELEASE,0);
        if (status) tell("Не удалось отключить голос. Перезагрузка отменена.");
    }
    return status;
}

static void restart(void)
{
    /* USER-mode VPO restart request. RESET alone resets peripherals only.
       Do not spin if unrecognised firmware returns to the caller. */
    __asm__ volatile ("mtps $0340\n\tmov $1,*%0\n\tnop" :: "i"(ROM_RESTART) : "memory","cc");
    ui_line("ПЗУ не выполнило перезагрузку.");
}

u16 module_main(u16 op,void *arg)
{
    (void)op;
    const char *line=arg;
    u8 reply=group_wait;
    group_wait=0;
    if (reply) {
        if (window_active!=(prior?WIN_BACKGROUND:0) || (prior && original!=window_app) ||
            (u16)(clock_seconds-asked)>60 ||
            !tool_word(line,warning&DIRTY?"не сохраняй":"да")) {
            cancel();
            return DN_OK;
        }
    } else {
        u16 status=parse(line);
        if (status==DN_UNHANDLED) return status;
        if (status) { tell("Уточните команду или имя окна. Ничего не закрыто."); return DN_OK; }
    }
    if (tool_mode || graphics_active || know_pending() || know_waiting() || know_running()) {
        tell("Сначала завершите текущий режим или ответьте на запрос.");
        return DN_OK;
    }
    if (operation==REBOOT && (transfer_active || fs_copying() || disk_active ||
        (!safe_mode && !native_tasks && !app_active() && dialog_status()!=dialog_ready))) {
        tell("Сначала завершите операцию или ответьте на запрос.");
        return DN_OK;
    }
    Place items[4];
    u8 count=window_active?parked+1:0;
    if (count && window_request(WIN_INSPECT,items)) {
        tell("Сначала ответьте на запрос окна."); return DN_OK;
    }
    if (operation==HIDE) {
        if (count) window_request(WIN_SHOW_DIALOG,0);
        ui_line(count?"Окна свёрнуты. Вернуть: Покажи окно.":"Открытых окон нет.");
        return DN_OK;
    }
    u8 found=0, risks=0;
    for (u8 i=0;i<count;i++) {
        u8 id=items[i].id;
        if (id==except) { items[i].mode=0; found=1; continue; }
        if (id==MOD_TEXT_WINDOW) {
            u16 status=module_call(id,WIN_CLOSE,0);
            if (status==DN_CONFIRM) risks|=DIRTY;
            else if (status) return status;
        }
        if ((id==MOD_FILES || items[i].parent==MOD_FILES) &&
            module_call(MOD_FILES,WIN_SUSPEND,0)) {
            tell("Файлы заняты. Завершите операцию или отмените её.");
            return DN_OK;
        }
        if (id==MOD_ARGON) {
            if (panel.playing) risks|=MUSIC;
            if (transfer_active) risks|=NET;
        }
    }
    if (except && !found) { tell("Это окно не открыто. Ничего не закрыто."); return DN_OK; }
    if ((operation==STOP || operation==REBOOT) && (native_tasks || app_active())) risks|=JOBS;
    if (operation!=REBOOT && !count && !risks) { tell(operation==STOP?"Нет работающих программ.":"Открытых окон нет."); return DN_OK; }
    if (reply && (risks & ~warning)) { cancel(); return DN_OK; }
    if (!reply && (risks || operation==REBOOT)) {
        prior=window_active; original=window_app;
        if (count) window_request(WIN_SHOW_DIALOG,0);
        ui_line(operation==REBOOT?"Перезагрузить компьютер?":operation==STOP?"Завершить программы?":"Закрыть окна?");
        if (operation==REBOOT) ui_line("Для старого ПЗУ выберите загрузочную дискету в FD0.");
        if (risks&DIRTY) ui_line("Несохранённый текст будет потерян.");
        if (risks&MUSIC) ui_line("Музыка остановится.");
        if (risks&NET) ui_line("Передача файла будет прервана.");
        if (risks&JOBS) ui_line("Фоновые программы будут остановлены.");
        ui_line(risks&DIRTY?"Введите «Не сохраняй» или «Отмена».":operation==REBOOT?
                "Введите да или нет в течение минуты. АР2 отменяет.":"Введите да или нет.");
        warning=risks; asked=clock_seconds; group_wait=1;
        return DN_OK;
    }
    if (operation==REBOOT && prepare_restart()) return DN_OK;
    if (count) {
        u16 result=window_request(WIN_CLOSE_GROUP,items);
        if (result) return result;
    }
    if (operation==STOP || operation==REBOOT) {
        if (native_tasks) {
            u16 status=module_call(MOD_NATIVE,NATIVE_CANCEL,0);
            if (status) return status;
        }
        if (app_active()) app_cancel();
    }
    if (operation==REBOOT) {
        restart();
        return DN_OK;
    }
    tell(except?"Оставлено выбранное окно.":operation==STOP?"Программы завершены.":"Окна закрыты.");
    return DN_OK;
}
