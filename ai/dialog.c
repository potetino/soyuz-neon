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
#include "coach.h"
#include "personal.h"
#define CALL abi_mailbox
#define CONFIRM_SECONDS 35
Goal unresolved;
static u8 pending, startup_faults;
u8 guide_topic, coaching, recent[6], suggested;
u8 plan_size, plan_steps[SKILL_STEPS];
u8 pending_call, target_disk;
static u16 last_second, expires;
u16 job_delay;
FileRef running_app;
char copy_name[NAME_CAP];
typedef char Manifest[160];
#define self (*(Manifest *)WORK_SELF)

void dialog_report(u16 error)
{
    if (module_call(MOD_DIALOG_IO, IO_ERROR, (void *)error)) {
        ui_text("! Ошибка "); ui_number(error); ui_put('\n');
    }
}

static void dialog_io(u16 op, void *arg)
{
    u16 status=module_call(MOD_DIALOG_IO,op,arg);
    if (status) { service_abort(); dialog_report(status); }
    module_drop(MOD_DIALOG_IO);
}

void dialog_persist(void)
{
    if (!safe_mode && session_save())
        ui_line("Текущий контекст не удалось сохранить.");
}

static void identify(void)
{
    /* The display font reserves FA and FB for « and ». */
    ui_line("Я \372СОЮЗ НЕОН\373 ПК 11/16.");
}

static void report(u16 item)
{
    u16 status = module_call(MOD_LANGUAGE, LANG_REPORT, (void *)item);
    if (status)
        dialog_report(status);
}

static u8 uses(const Phrase *p, u8 word)
{
    for (u8 i = 0; i < p->count; ++i)
        if (p->tags[i] == word)
            return 1;
    return 0;
}

static void list(const Goal *goal)
{
    u16 status = module_call(MOD_LANGUAGE, LANG_LIST, (void *)goal);
    if (status)
        dialog_report(status);
}

void select_ref(const FileRef *ref)
{
    for (u8 i = 0; i < session.count; ++i) {
        FileRef *entry = &session.results[i];
        if (entry->serial == ref->serial && entry->volume == ref->volume &&
            !memcmp(&entry->file, &ref->file, sizeof(File))) {
            session.selected = i + 1;
            return;
        }
    }
    session.count = session.selected = 1;
    session.results[0] = *ref;
}

void begin_confirmation(u8 kind, u8 operation)
{
    pending = kind;
    pending_call = operation;
    expires = clock_seconds + CONFIRM_SECONDS;
}

u16 dialog_exec(const FileRef *file)
{
    u8 had_script = app_active();
    CALL.ref = *file;
    u16 status = service(EXEC);
    if (!status) {
        if (!had_script && app_active())
            running_app = *file;
        else {
            select_ref(file);
            dialog_persist();
        }
    }
    return status;
}

static void actions(const Goal *goal, u8 clear)
{
    switch (goal->action) {
    case A_HELP: show_help(); break;
    case A_SELF: identify(); break;
    case A_STATUS: report(REPORT_STATE); break;
    case A_MEMORY: service(MEMINFO); show_memory(); break;
    case A_TIME: report(REPORT_TIME); break;
    case A_VOLUMES: report(REPORT_VOLUMES); break;
    case A_DEVICES:
        if (module_call(MOD_PANEL, PANEL_DEVICES, 0))
            report(REPORT_VOLUMES);
        break;
    case A_TASKS: report(REPORT_TASKS); break;
    case A_LIST: list(goal); break;
    case A_RUN: case A_READ: case A_COPY: case A_DELETE: case A_RENAME:
        dialog_io(IO_OBJECT,(void *)goal);
        break;
    default: {
        OtherAction req={goal,clear};
        dialog_io(IO_OTHER,&req);
    }
    }
}

u16 semantic_turn(void *request,u16 route)
{
    if (pending || safe_mode || know_running() || fs_copying()) return DN_BUSY;
    u16 rc=module_call(MOD_MEANING,route,request);
    if (rc==SEM_ASK) {
        coaching=SEM_ASK;
        expires=clock_seconds+CONFIRM_SECONDS;
        return DN_DONE;
    }
    coaching=0;
    if (ram_banks<256) module_drop(MOD_MEANING);
    return rc;
}

static void cancel_coach(void)
{
    if (coaching==SEM_ASK) module_drop(MOD_MEANING);
    if (coaching==PLAN_CLOCK) {
        module_call(MOD_PLAN,PLAN_ABORT,0);
        module_drop(MOD_PLAN);
    }
    coaching=0;
    module_drop(MOD_COACH);
}

void dialog_submit(const char *line)
{
    fd_unit=255; /* Never attribute a previous drive's status to this command. */
    /* The only dispatcher is the foreground editor. Keep its 417-byte parse
       buffer off the kernel stack used by nested volume and window calls. */
    static Phrase phrase;
    u16 parsed = phrase_parse(line, &phrase);
    if (parsed && parsed != DN_INVALID) {
        dialog_report(parsed);
        return;
    }
    if (parsed || !phrase.count) {
        ui_line("Слишком сложная или пустая фраза.");
        return;
    }
    u8 tag = phrase.tags[0];
    if (!tag && phrase.count == 1 && text_equal(phrase.words[0], "отмена"))
        tag = A_CANCEL;
    u8 choice = reply_confirm(&phrase);
    if (choice == REPLY_NO || (phrase.count == 1 && tag == A_CANCEL)) {
        dialog_cancel();
        return;
    }
    if (app_waiting()) {
        if (tool_word(line, "закрой программу") || tool_word(line, "заверши программу")) {
            app_cancel();
            ui_line("Программа завершена. Диалог открыт.");
            return;
        }
        if (app_answer(reply_number(&phrase))) {
            ui_role(UI_QUESTION);
            ui_line("Укажите одно число от 0 до 9. АР2 отменяет.");
            ui_role(UI_REPLY);
        }
        return;
    }
    if (know_pending() || know_waiting()) {
        if (choice == REPLY_YES) {
            know_answer(1);
            pending = P_NONE;
        } else {
            ui_line("Ожидаю да или нет.");
        }
        return;
    }
    if (know_running()) {
        dialog_report(DN_BUSY);
        return;
    }
    if (pending == P_CONFIRM || pending == P_RESET || pending == P_DISK) {
        if (choice == REPLY_YES) {
            u8 mode = pending;
            pending = P_NONE;
            if (mode == P_DISK) { disk_active = 1; return; }
            if (mode == P_RESET) {
                u16 status = session_reset();
                if (status)
                    dialog_report(status);
                else {
                    startup_faults &= ~2;
                    safe_mode = startup_faults != 0;
                    plan_size=guide_topic=suggested=0;
                    memset(recent,0,sizeof(recent));
                    editor_forget();
                    ui_line("Сеанс сброшен.");
                }
            } else
                dialog_io(IO_CONFIRM,0);
            return;
        }
        ui_line("Ожидаю да или нет для указанного объекта.");
        return;
    }
    if (coaching==PLAN_CLOCK) {
        if (phrase.count!=1 || choice!=REPLY_YES) { ui_line("Ожидаю да или нет."); return; }
        coaching=0;
        u16 rc=module_call(MOD_PLAN,PLAN_CLOCK,0);
        module_drop(MOD_PLAN);
        if (rc) dialog_report(rc);
        return;
    }
    if (coaching && !safe_mode && !pending) {
        u16 result=module_call(MOD_COACH,coaching,&phrase);
        if (result==DN_CONFIRM || (coaching==COACH_STEP &&
            (result==DN_INVALID || result==DN_DENIED || result==DN_FULL))) {
            expires=clock_seconds+CONFIRM_SECONDS;
            return;
        }
        coaching=0;
        module_drop(MOD_COACH);
        if (result==DN_OK && know_handle(&phrase) && know_pending())
            expires=clock_seconds+CONFIRM_SECONDS;
        return;
    }
    if (uses(&phrase, S_NEGATE)) {
        ui_line("Команда с отрицанием пропущена.");
        return;
    }
    if (fs_copying()) {
        if (tag == A_TASKS)
            report(REPORT_TASKS);
        else
            dialog_report(DN_BUSY);
        return;
    }
    if (!pending && !safe_mode && (module_call(MOD_ASSIST,PERSON_MATCH,(void *)line)==DN_DONE ||
        phrase_matches(line,"научи\0исправь\0объясни\0расскажи\0подробнее\0что такое\0",1))) {
        PhraseInput req={line,&phrase};
        u16 rc=module_call(MOD_PLAN,PLAN_ROUTE,&req);
        if (rc!=DN_CONFIRM) module_drop(MOD_PLAN);
        if (rc==DN_CONFIRM || rc==PLAN_TEACH) {
            coaching=rc==DN_CONFIRM?PLAN_CLOCK:COACH_STEP;
            expires=clock_seconds+CONFIRM_SECONDS;
            return;
        }
        if (rc!=DN_UNHANDLED) {
            if (!rc && know_handle(&phrase) && know_pending()) expires=clock_seconds+CONFIRM_SECONDS;
            else if (rc && rc!=DN_DONE) dialog_report(rc);
            return;
        }
    }
    /* Resolve the whole phrase before interpreting a loose list or launch.
       Do not touch pending replies, teaching literals or file edits. */
    if (!pending && !safe_mode && phrase.count>1 &&
        (tag<=A_RUN || tag==A_COPY || tag==A_USE || tag>=S_GAME) &&
        !(tag==A_RUN && phrase.tags[1]==S_APP && phrase.count<=4) &&
        !(phrase.count==2 && (tag==A_SELF || tag==A_MEMORY || tag==A_TIME ||
             tag==A_DEVICES || tag==A_TASKS || (tag==A_LIST && phrase.tags[1] &&
             phrase.tags[1]<=A_VOLUMES)))) {
        Correction request = {&phrase,line,rewritten};
        u16 status=module_call(MOD_RESOLVE,0,&request);
        if (ram_banks<256 || bank_available()<8) module_drop(MOD_RESOLVE);
        if (status==DN_DONE) return;
        if (status!=DN_UNHANDLED) {
            if (status) { dialog_report(status); return; }
            line=rewritten;
            if (phrase_parse(line,&phrase) || !phrase.count) return;
            tag=phrase.tags[0];
        }
    }
    if (!pending && (tag == S_IGNORE || !tag) &&
        module_call(MOD_LANGUAGE, LANG_GREETING, (void *)line) == DN_OK)
        return;
    u8 corrected = 0;
dispatch:
    if (!pending && phrase.tags[1] == S_APP && (tag == A_RUN || (tag == A_LIST && phrase.count == 2))) {
        u16 status = program_request(tag == A_RUN ? PROGRAM_RUN : PROGRAM_LIST, line);
        if (status)
            dialog_report(status);
        return;
    }
    if (!pending && (tag == A_LIST || tag == A_READ || tag == A_INSTALL ||
        tag == A_DELETE || !tag || tag == A_RUN || tag == A_RENAME) &&
        !(tag == A_LIST && phrase.count == 2 && phrase.tags[1] &&
          phrase.tags[1] <= A_VOLUMES)) {
        u16 status = program_request(PROGRAM_SYSTEM_LINE, line);
        if (status != DN_UNHANDLED) {
            if (status)
                dialog_report(status);
            return;
        }
    }
    if (!pending && !safe_mode && !corrected &&
        (tag <= A_RUN || tag >= S_GAME) &&
        (uses(&phrase, 0) || (phrase.count > 1 && phrase.tags[phrase.count-1] == A_LIST))) {
        Correction request = {&phrase, line, rewritten};
        u16 status = module_call(MOD_UNDERSTAND, CORRECT_DIALOG, &request);
        if (status == DN_DONE)
            return;
        if (!status) {
            line = rewritten;
            if (phrase_parse(line, &phrase) || !phrase.count)
                return;
            corrected = 1;
            tag = phrase.tags[0];
            goto dispatch;
        }
    }
    if (!pending && know_handle(&phrase)) {
        if (know_pending())
            expires = clock_seconds + CONFIRM_SECONDS;
        return;
    }
    if (!pending && module_call(MOD_LANGUAGE, LANG_RESOURCE, &phrase) == DN_OK)
        return;
    if (!phrase.tags[0] && phrase.count==1)
        phrase.tags[0] = know_alias(phrase.words[0]);

    Goal goal;
    goal_parse(&phrase, &goal);
    if (pending == P_PICK) {
        if (goal.action || goal.unknown || goal.conflict || (!goal.ordinal && !goal.name[0][0])) {
            ui_line("Укажите номер или имя из списка. АР2 отменяет.");
            return;
        }
        unresolved.ordinal = goal.ordinal;
        if (goal.name[0][0])
            text_copy(unresolved.name[0], goal.name[0], NAME_CAP);
        pending = P_NONE;
        dialog_io(IO_OBJECT,&unresolved);
        return;
    }
    if (goal.action==A_LIST && (goal.name[0][0] || goal.ordinal || goal.reference)) {
        ui_line("Что сделать с файлом? Уточните имя или номер.");
        return;
    }
    if (goal.unknown || goal.conflict) {
        if (goal.conflict)
            ui_line("Уточните действие или диск.");
        else {
            if (!safe_mode && phrase.count==1 && !tag && !window_active && !native_capture) {
                if (module_call(MOD_COACH,COACH_UNKNOWN,&phrase)==DN_CONFIRM) {
                    coaching=COACH_HINT;
                    expires=clock_seconds+CONFIRM_SECONDS;
                    return;
                }
                module_drop(MOD_COACH);
            }
            ui_text("Не понимаю слово «");
            ui_text(phrase.words[goal.unknown - 1]);
            ui_line("». Уточните фразу.");
        }
        return;
    }
    if (tag != A_CLEAR)
        text_copy(session.history, line, sizeof(session.history));
    u8 clear = goal.action != A_CLEAR ? 0 : uses(&phrase, S_SESSION) ? S_SESSION :
               uses(&phrase, S_HISTORY) ? S_HISTORY : 0;
    actions(&goal, clear);
    if (!safe_mode && goal.action>=A_STATUS && goal.action<=A_VOLUMES) {
        module_call(MOD_PHRASES,OBSERVE,&goal.action);
        if (suggested)
            expires=clock_seconds+CONFIRM_SECONDS;
    } else suggested=0;
}

void dialog_init(void)
{
    u16 mounted = fs_mount(PRIMARY);
    u16 status = mounted;
    FileRef manifest;
    if (!status)
        status = fs_lookup(PRIMARY, "SELF.TXT", &manifest);
    u16 previous = bank_window(WORK_BANK);
    memset(self, 0, sizeof(self));
    if (!status)
        status = fs_load(&manifest, self, sizeof(self) - 1);
    if (!status && memcmp(self, DN_BANNER "\n", sizeof(DN_BANNER)) &&
        memcmp(self, "NEODIA 0.6\n", 11) &&
        memcmp(self, "NEODIA 0.5\n", 11) &&
        memcmp(self, "NEODIA 0.4\n", 11) &&
        memcmp(self, "NEODIA 0.3\n", 11) &&
        memcmp(self, "DN 0.2\n", 7))
        status = DN_FORMAT;
    if (status) {
        self[0] = 0;
        startup_faults |= 1;
    }
    bank_restore(previous);
    ui_operation("ДАННЫЕ", status ? "SELF.TXT" : manifest.file.name, status);
    if (mounted || lex_init())
        startup_faults |= 1;
    if (!mounted) {
        status = session_load();
        if (status && status != DN_MISSING)
            startup_faults |= 2;
        ui_operation("СЕАНС", status == DN_MISSING ? "ПУСТО" : 0,
                     status == DN_MISSING ? DN_OK : status);
        status = know_load();
        if (status && status != DN_MISSING)
            startup_faults |= 4;
        ui_operation("ЗНАНИЯ", status == DN_MISSING ? "ПУСТО" : 0,
                     status == DN_MISSING ? DN_OK : status);
    }
    safe_mode = startup_faults != 0;

    if (startup_faults)
        ui_operation("РЕЖИМ", "БЕЗОПАСНЫЙ", DN_OK);
    if (!safe_mode)
        editor_seed(session.history);
}

void dialog_step(void)
{
    u16 second = clock_seconds;
    if (last_second != second) {
        last_second = second;
        if (suggested && (u16)(second-expires)<0x8000) suggested=0;
        if (coaching && (u16)(second-expires)<0x8000) {
            if (coaching==COACH_STEP || coaching==SEM_ASK || coaching==PLAN_CLOCK) ui_line("Время на ответ истекло.");
            cancel_coach();
        }
        if ((pending || know_pending() || know_waiting()) &&
            (u16)(second - expires) < 0x8000) {
            pending = P_NONE;
            service_abort();
            know_abort();
            ui_line("Время на ответ истекло.");
        }
    }

    if (fs_copying() && --job_delay == 0) {
        u16 status = fs_step();
        if (status)
            ui_operation("КОПИЯ", copy_name, status);
        if (status == DN_DONE) {
            ui_text("Скопировано и проверено: ");
            ui_line(copy_name);
            dialog_persist();
        } else if (status)
            dialog_report(status);
        job_delay = STEP_DELAY;
    }
    if (app_active() && !app_waiting() && app_step() == DN_DONE) {
        ui_operation("ВЫХОД", running_app.file.name, DN_DONE);
        if (running_app.file.type) {
            select_ref(&running_app);
            dialog_persist();
        }
    }
    if (native_tasks)
        module_call(MOD_NATIVE, NATIVE_STEP, 0);
    if (know_running() && !know_waiting()) {
        know_step();
        if (know_waiting())
            expires = clock_seconds + CONFIRM_SECONDS;
    }
}

void dialog_cancel(void)
{
    suggested=plan_size=0;
    if (coaching) cancel_coach();
    pending = P_NONE;
    service(CANCEL);
    know_abort();
    ui_line("Отменено.");
}

const char dialog_ready[] = "Справка  УПР+Х";

const char *dialog_status(void)
{
    if (window_active == WIN_LANGUAGE)
        return "Управление фразами";
    if (resource_tests_active())
        return "Тесты";
    if (tool_mode)
        return tool_mode == TOOL_EDIT ? "Блокнот" : "Файлы";
    if (safe_mode)
        return "Безопасный режим";
    if (fs_copying())
        return "Копирование";
    if (app_active() || native_tasks)
        return "Приложение";
    if (coaching==COACH_STEP || coaching==SEM_ASK || coaching==PLAN_CLOCK || pending || know_pending() || know_waiting())
        return "Ожидаю ответа";
    if (know_running())
        return "Навык";
    return dialog_ready;
}

u16 know_dispatch(u8 action)
{
    Goal goal;
    memset(&goal, 0, sizeof(goal));
    goal.action = action;
    goal.volume = goal.target_volume = NO_VOLUME;
    actions(&goal, 0);
    return action == A_DEVICES ? fs_health(FD0_VOLUME) : DN_OK;
}
