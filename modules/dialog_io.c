#include "abi.h"
#include "language.h"
#include "knowledge.h"
#include "module.h"
#include "native.h"
#include "tools_ui.h"
#include "programs.h"
#include "window.h"
#include "dialogue.h"
#include "panel.h"
#include "correction.h"


#include "dialog_io.h"
#define CALL abi_mailbox

/* Only the foreground caller holds the pending operation, copy state and
   file selection. No bank-local pointer survives return or a user prompt. */
static void explain(u16 error)
{
    ui_text("! ");
    switch (error) {
    case DN_NO_MEDIA: ui_line("Диск отсутствует."); break;
    case DN_TIMEOUT: ui_line("Истекло время ожидания диска."); break;
    case DN_IO: ui_line("Ошибка ввода-вывода."); break;
    case DN_FORMAT: ui_line("Неизвестный или повреждённый формат."); break;
    case DN_CRC: ui_line("Контрольная сумма не совпала."); break;
    case DN_STALE: ui_line("Объект изменился. Запросите список заново."); break;
    case DN_MISSING: ui_line("Файл не найден."); break;
    case DN_READ_ONLY: ui_line("Том доступен только для чтения."); break;
    case DN_TEXT_LIMIT: ui_line("Предел редактора 4096 байт."); break;
    case DN_NAME_LIMIT: ui_line("Имя до 8 знаков, расширение до 3."); break;
    case DN_FULL: ui_line("На диске нет места для операции."); break;
    case DN_EXISTS: ui_line("Такое имя уже существует."); break;
    case DN_BUSY: ui_line("Операция ещё выполняется. АР2 отменяет её."); break;
    case DN_DENIED: ui_line("Тип объекта или правила запрещают операцию."); break;
    default: ui_line("Такая операция недоступна."); break;
    }
    if(fd_phase && fd_phase<=FD_WRITING && fd_unit<2 &&
       (error==DN_NO_MEDIA || error==DN_TIMEOUT || error==DN_IO || error==DN_READ_ONLY)){
        static const char *const phase[]={"","настройка","дорожка 0","переход","чтение","запись"};
        static const char digits[]="0123456789ABCDEF";
        ui_text(fd_unit?"FD1  ":"FD0  ");ui_text(phase[fd_phase]);
        ui_text("  сектор ");ui_number(fd_block);
        if(error!=DN_TIMEOUT){
            ui_text("  ST0/1/2");
            for(u8 i=0;i<3;i++){
                ui_put(' ');ui_put(digits[fd_result[i]>>4]);ui_put(digits[fd_result[i]&15]);
            }
        }
        ui_put('\n');
        if(error==DN_NO_MEDIA)ui_line(fd_unit?
            "Для FD0 укажите в команде «с дискеты 0».":
            "Выберите образ в FD0 и повторите после готовности.");
    }
}

static u16 resolve(const Goal *goal, FileRef *ref)
{
    if (goal->name[0][0]) {
        CALL.volume = goal->volume == NO_VOLUME ? session.volume : goal->volume;
        u16 status = fs_mount(CALL.volume);
        if (status)
            return status;
        text_copy(CALL.name, goal->name[0], sizeof(CALL.name));
        status = service(FILESTAT);
        if (!status)
            *ref = CALL.ref;
        return status;
    }

    u8 row = goal->ordinal;
    if (!row && goal->reference)
        row = session.selected;
    if (!row && session.count == 1)
        row = 1;
    if (!row)
        return session.count ? DN_CONFIRM : DN_MISSING;
    if (row > session.count)
        return DN_MISSING;
    *ref = session.results[row - 1];
    if (goal->volume != NO_VOLUME && goal->volume != ref->volume)
        return DN_STALE;
    u16 status = fs_mount(ref->volume);
    return status ? status : fs_check(ref);
}

static void run_edit(u16 op, u8 approved)
{
    CALL.flags = approved ? CALL_APPROVED : 0;
    u16 status = service(op);
    if (status) {
        dialog_report(status);
        return;
    }
    if (op == COPY) {
        job_delay = STEP_DELAY;
        ui_text("Копирую ");
        ui_text(copy_name);
        ui_text(" на ");
        ui_text(volume_name(target_disk));
        ui_line(". АР2 — отмена.");
    } else {
        ui_line(op == DELETE ? "Файл удалён." : "Файл переименован.");
        session.selected = 0;
        dialog_persist();
    }
}

static void plan_edit(const Goal *goal, const FileRef *ref)
{
    u8 op = goal->action == A_COPY ? COPY : goal->action == A_DELETE ? DELETE : RENAME;
    target_disk = op != COPY ? ref->volume :
                  goal->target_volume == NO_VOLUME ? PRIMARY : goal->target_volume;
    CALL.volume = target_disk;
    if (op == RENAME && !goal->name[1][0]) {
        ui_line("Укажите исходное и новое имя с расширением.");
        return;
    }
    const char *name = goal->name[1][0] ? goal->name[1] : ref->file.name;
    text_copy(CALL.name, name, sizeof(CALL.name));
    CALL.ref = *ref;
    CALL.flags = CALL_PREPARE;
    u16 status = service(op);
    if (status) {
        dialog_report(status);
        return;
    }
    if (op == RENAME && CALL.value) {
        dialog_report(DN_EXISTS);
        return;
    }
    if (op == COPY) {
        text_copy(copy_name, name, sizeof(copy_name));
        if (!CALL.value) {
            run_edit(COPY, 0);
            return;
        }
    }
    status = module_call(MOD_LANGUAGE, LANG_EDIT_PROMPT, (void *)(u16)op);
    if (status) { dialog_report(status); return; }
    begin_confirmation(P_CONFIRM, op);
}

static void object_action(const Goal *goal)
{
    FileRef ref;
    u16 status = resolve(goal, &ref);
    if (status == DN_CONFIRM) {
        unresolved = *goal;
        begin_confirmation(P_PICK, 0);
        ui_role(UI_QUESTION);
        ui_line("Какой объект? Введите номер из списка или имя.");
        ui_role(UI_REPLY);
        return;
    }
    if (status) {
        dialog_report(status);
        return;
    }
    switch (goal->action) {
    case A_RUN: {
        status = dialog_exec(&ref);
        if (status)
            dialog_report(status);
        break;
    }
    case A_READ:
        status = module_call(MOD_LANGUAGE, LANG_READ_FILE, &ref);
        if (status == DN_DONE) {
            select_ref(&ref);
            dialog_persist();
        } else if (status) {
            dialog_report(status);
        }
        break;
    default:
        plan_edit(goal, &ref);
        break;
    }
}


u16 module_main(u16 op, void *arg)
{
    switch (op) {
    case IO_ERROR: explain((u16)arg); return DN_OK;
    case IO_OBJECT: object_action(arg); return DN_OK;
    case IO_CONFIRM: run_edit(pending_call,1); return DN_OK;
    case IO_OTHER: break;
    default: return DN_INVALID;
    }
    OtherAction *request=arg;
    const Goal *goal=request->goal;
    u8 clear=request->clear;
    switch (goal->action) {
    case A_USE:
        if (goal->volume == NO_VOLUME) {
            ui_line("Выберите IDE/CF, Диск 0 или Диск 1.");
            break;
        }
        if (fs_mount(goal->volume)) {
            dialog_report(fs_health(goal->volume));
            break;
        }
        session.volume = goal->volume;
        ui_text("Выбран ");
        ui_line(volume_name(session.volume));
        dialog_persist();
        break;
    case A_CLEAR:
        if (clear == S_SESSION) {
            ui_role(UI_QUESTION);
            ui_line("Сбросить сохранённый сеанс IDE/CF?");
            ui_line("Введите да или нет.");
            ui_role(UI_REPLY);
            begin_confirmation(P_RESET, 0);
        } else if (clear == S_HISTORY) {
            editor_forget();
            ui_clear();
            memset(session.history, 0, sizeof(session.history));
            dialog_persist();
            ui_line("История очищена.");
        } else {
            ui_line("Что очистить: историю или сеанс?");
        }
        break;
    case A_FORMAT:
        ui_line("Открыть дисковую утилиту? Да или нет.");
        ui_line("Носитель и действие выберите вручную.");
        begin_confirmation(P_DISK, 0);
        break;
    default:
        ui_line("Команда не распознана. Введите помощь.");
    }
    return DN_OK;
}
