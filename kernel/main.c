#include "abi.h"
#include "banks.h"
#include "tools_ui.h"
#include "native.h"
#include "language.h"
#include "desk.h"
#include "coach.h"
#include "personal.h"
#include "knowledge.h"
#include "voice.h"
u8 group_wait, voice_active;
u8 parked, parked_argon, transfer_active, play_ended, chooser;
#include "dialogue.h"
#include "correction.h"
#include "display.h"
#include "programs.h"
#include "panel.h"
#include "system_tools.h"

extern volatile u16 boot_probe;
extern volatile u16 fault_vector, fault_psw, fault_sp;

#include "alarm.h"
Alarm alarm_state;
u16 ram_banks;
u8 safe_mode, disk_active;
u8 tool_mode, window_active, window_app, window_utility, help_open;
char rewritten[LINE_MAX + 1];
u8 system_locale, system_sound = 1, system_mouse = 2;
u16 boot_abi;
static u8 screen_active, phase;
u8 diagnostic;
PanelStatus panel;
static u8 panel_online;
static u16 panel_tick;

static void panel_present(void)
{
    if (!panel_online || graphics_active)
        return;
    u16 tick = clock_panel_tick();
    if (tick != panel_tick || panel.rebuild || (panel.events & PANEL_REQUEST)) {
        panel_tick = tick;
        module_call(MOD_PANEL, PANEL_UPDATE, (void *)tick);
    }
}

void show_memory(void)
{
    u16 status = module_call(MOD_DIAGNOSTICS, DIAG_MEMORY, 0);
    if (status)
        dialog_report(status);
}

static void octal(u16 n)
{
    for (i8 shift = 15; shift >= 0; shift -= 3)
        ui_put('0' + ((n >> shift) & 7));
}

void kernel_panic(void)
{
    if (!screen_active)
        for (;;) { }
    ui_line("Ловушка ядра. Запись закрыта.");
    ui_text("Вектор ");
    octal(fault_vector);
    ui_text(" PC ");
    octal(fault_pc);
    ui_put('\n');
    ui_text("SP ");
    octal(fault_sp);
    ui_text(" PSW ");
    octal(fault_psw);
    ui_put('\n');
    ui_text("Этап ");
    ui_number(phase);
    ui_put('\n');
    ui_operation("ЛОВУШКА", 0, DN_IO);
    ui_present();
    graphics_table(CONSOLE_TAS);
    keyboard_enable();
    for (;;) {
        u8 key = keyboard_poll();
        if (key == (u8)'м' || key == 'm') {
            ui_number(ram_banks * 8);
            ui_line(" КиБ ОЗУ");
            ui_present();
        }
    }
}

u16 window_request(u16 op, void *arg)
{
    u16 status = module_call(MOD_WINDOW, op, arg);
    if (!window_active) {
        module_drop(MOD_WINDOW);
        module_drop(MOD_DESK);
    }
    return status;
}

u16 program_request(u16 op, const char *line)
{
    u16 status = module_call(MOD_PROGRAMS, op, (void *)line);
    /* Keep the stateless dispatcher warm on larger configurations. */
    if (ram_banks < 256 || native_tasks || bank_available() < 8)
        module_drop(MOD_PROGRAMS);
    return status;
}

void show_help(void)
{
    if (help_open)
        return;
    ui_pointer(0, 0, 0);
    if (window_active && window_app == MOD_A2PICO)
        module_call(MOD_A2PICO, WIN_SUSPEND, 0);
    if (module_call(MOD_HELP, 0, 0)) {
        ui_line("Справка недоступна.");
        return;
    }
    help_open = 1;
    ui_present();
    panel.events &= ~PANEL_REQUEST;
    panel_present();
}

static void dismiss_help(void)
{
    help_open = 0;
    module_drop(MOD_HELP);
    if (graphics_active)
        graphics_table(GRAPHICS_TAS);
    else if (window_active && window_active != WIN_BACKGROUND)
        window_request(WIN_REDRAW, 0);
    else
        ui_window_restore();
}

static const char controls[] = "дай управление\0ручное управление\0управлять\0control\0"
    "передай управление\0отдай управление\0";
#define TRANSFER_ONLY (controls + sizeof("дай управление\0ручное управление\0управлять\0control"))

const char *phrase_matches(const char *line, const char *list, u8 prefix)
{
    while (*list) {
        const char *tail = tool_arg(line, list);
        if (tail && (prefix || !*tail)) return tail;
        list += text_length(list) + 1;
    }
    return 0;
}

void submit_line(const char *line)
{
    if (panel_online && panel.language_ready && !diagnostic && !safe_mode && !graphics_active) {
        panel.events |= PANEL_REQUEST;
        panel_present();
    }
    if (group_wait) goto group_reply;
    if (!diagnostic && !window_active && !native_capture && !tool_mode &&
        (know_pending() || know_waiting())) {
        if (line != rewritten) dialog_submit(line);
        return;
    }
    if (coaching && line!=rewritten && !diagnostic && !window_active && !tool_mode && !native_capture &&
        (coaching==COACH_STEP || coaching==PLAN_CLOCK || tool_arg(line,"это") || tool_arg(line,"я имел в виду") || tool_arg(line,"я имела в виду"))) {
        dialog_submit(line);
        return;
    }
    if (coaching==COACH_HINT) {
        coaching=0;
        module_drop(MOD_COACH);
    }
    if (!diagnostic && !window_active && !native_capture && !tool_mode && line!=rewritten) {
        const char *voice = tool_arg(line, "голос");
        if (voice) {
            u16 result = module_call(MOD_VOICE, VOICE_COMMAND, (void *)voice);
            if (result) dialog_report(result);
            return;
        }
        char direct[LINE_MAX+1];
        Rewrite request={line,direct};
        u16 rc=coaching==SEM_ASK?SEM_REPLY:module_call(MOD_ASSIST,PERSON_ROUTE,&request);
        if (rc==SEM_HOME || rc==SEM_TIME || rc==SEM_REPLY) rc=semantic_turn(&request,rc);
        if (rc==DN_DONE) return;
        if (!rc) {dialog_submit(direct);return;}
        if (rc!=DN_UNHANDLED) {dialog_report(rc);return;}
    }
    if (!diagnostic && phrase_matches(line, "помощь\0справка\0help\0?\0команды\0подсказки\0"
            "покажи справку\0список команд\0покажи команды\0что ты умеешь?\0", 0)) {
        show_help();
        return;
    }
    if (!diagnostic) {
        const char *alarm = phrase_matches(line, "будильник\0поставь будильник\0заведи будильник\0", 1);
        u16 operation = DIAG_ALARM;
        if (!alarm) {
            alarm = tool_arg(line, "добавь будильник");
            operation = DIAG_ADD_ALARM;
        }
        if (!alarm) {
            alarm = tool_arg(line, "отмени будильник");
            operation = DIAG_REMOVE_ALARM;
        }
        if (alarm) {
            u16 err = module_call(MOD_DIAGNOSTICS, operation, (void *)alarm);
            if (err) dialog_report(err);
            return;
        }
        Rewrite rewrite = {line, rewritten};
        u8 context = window_active || native_capture || tool_mode;
        u16 status = module_call(context ? MOD_APP_PHRASES : MOD_PHRASES, NORMALIZE, &rewrite);
        if (status == DN_UNHANDLED && window_active &&
            (window_active == WIN_BACKGROUND || phrase_matches(line, controls, 1)))
            status = module_call(MOD_PHRASES, NORMALIZE, &rewrite);
        if (status == DN_DONE)
            return;
        if (!status)
            line = rewritten;
        if (status==DN_GROUP) {
        group_reply:
            /* Only operator input can confirm a pending group operation. */
            if (line==rewritten) return;
            u16 rc=module_call(MOD_GROUP,0,(void *)line);
            if (!group_wait) module_drop(MOD_GROUP);
            if (rc!=DN_UNHANDLED) {
                if (rc) dialog_report(rc);
                return;
            }
        }
    }
    if (diagnostic) {
        module_call(MOD_DIAGNOSTICS, DIAG_CONSOLE, (void *)line);
    } else if (phrase_matches(line, TRANSFER_ONLY, 1)) {
        u16 status = program_request(PROGRAM_TRANSFER, line);
        if (status)
            dialog_report(status);
    } else if (window_active) {
        if (window_request(WIN_LINE, (void *)line) == DN_UNHANDLED) {
            Rewrite rewrite = {line, rewritten};
            u16 routed=module_call(MOD_CONTEXT,0,&rewrite);
            if (ram_banks<256 || bank_available()<8) module_drop(MOD_CONTEXT);
            if (routed==DN_DONE) return;
            if (routed==DN_OK) {
                window_request(WIN_LINE,rewritten);
                return;
            }
            if (routed!=DN_UNHANDLED) {
                window_row(WINDOW_MESSAGE,"Не удалось разобрать команду.",UI_QUESTION,-1);
                return;
            }
            if (line!=rewritten && !module_call(MOD_PHRASES,NORMALIZE,&rewrite))
                line=rewritten;
            if (window_active==WIN_LANGUAGE) {
                routed=module_call(MOD_CONTEXT,WINDOW_HINT,(void *)line);
                if (ram_banks<256 || bank_available()<8) module_drop(MOD_CONTEXT);
                if (routed!=DN_UNHANDLED) return;
            }
            window_request(WIN_SHOW_DIALOG, 0);
            dialog_submit(line);
        }
    } else if (native_capture == NATIVE_LANGUAGE) {
        u16 status = program_request(PROGRAM_NATIVE_LINE, line);
        if (status == DN_UNHANDLED)
            dialog_submit(line);
        else if (status)
            dialog_report(status);
    } else if (tool_mode) {
        module_call(tool_mode == TOOL_EDIT ? MOD_EDITOR : MOD_TOOLS, TOOL_LINE, (void *)line);
        if (!tool_mode)
            module_drop(MOD_APP_PHRASES);
    } else if (tool_word(line, "файлы") || tool_word(line, "блокнот")) {
        u16 status = module_call(tool_word(line, "файлы") ? MOD_TOOLS : MOD_EDITOR, TOOL_OPEN, 0);
        if (status)
            dialog_report(status);
    } else {
        dialog_submit(line);
    }
}

static __attribute__((noinline)) u16 run_disk(void)
{
    u16 rc=module_call(MOD_DISK,0,0);
    disk_active=0;
    for(u8 i=MOD_DISK;i<MOD_COUNT;i++)module_drop(i);
    return rc;
}

void kernel_main(void)
{
    phase = 1;
    banks_init();
    video_init();
    screen_active = 1;
    phase = 2;
    ram_banks = ((arena_bank + WINDOW_STEP - 1) >> 5) + arena_pages;
    if (rom_map_bytes & 0x8000) { disk_active=2; rom_map_bytes &= 0x7fff; }
    if (rom_map_bytes <= ROM_MAP_MAX && rom_map_bytes * 4 >= ram_banks)
        ram_banks = rom_map_bytes * 4;
    else
        rom_map_bytes = 0;
    clock_init();
    keyboard_enable();
    ui_operation("ЯДРО", 0, DN_OK);
    if(disk_active)run_disk();
    phase = 3;
    dialog_init();
    panel.language_ready = module_call(MOD_LANGUAGE, LANG_PROBE, 0) == DN_OK;
    phase = 4;
    editor_redraw();
    ui_status(dialog_status(), rtc_now);
    ui_present();
    if (module_call(MOD_SPLASH, 0, 0))
        graphics_table(CONSOLE_TAS);
    module_drop(MOD_SPLASH);
    module_call(MOD_SYSTEM, UTIL_LOAD, 0);
    module_drop(MOD_SYSTEM);
    module_call(MOD_PHRASES, WARMUP, 0);
    if (!safe_mode && ram_banks>=256) module_call(MOD_RESOLVE,0,0);
    ui_status(dialog_status(), rtc_now);
    panel_tick = clock_panel_tick();
    panel_online = module_call(MOD_PANEL, PANEL_START, (void *)panel_tick) == DN_OK;
    boot_abi = kernel_syscall(MEMINFO, &abi_mailbox, sizeof(abi_mailbox));
    if (!boot_abi && abi_mailbox.info[0] == ram_banks)
        boot_abi = kernel_syscall(MEMINFO, &abi_mailbox, 1) == DN_INVALID ? 1 : 0;
    boot_probe = 044116;
    phase = 5;

    u8 old_language = language;
    u16 guard_tick = clock_quarters;
    u8 old_clock_elapsed = clock_elapsed;
    u32 old_clock = rtc_now;
    const char *old_status = dialog_status();
    for (;;) {
        stack_check();
        if (guard_tick != clock_quarters) {
            guard_tick = clock_quarters;
            stack_scan();
        }
        if (disk_active) {
            u16 rc=run_disk();
            if (rc) dialog_report(rc);
            ui_present();
            continue;
        }
        u8 key = keyboard_poll();
        if (voice_active && !key)
            module_call(MOD_VOICE, VOICE_TICK, 0);
        if (parked_argon || (chooser && window_app==MOD_ARGON))
            module_call(MOD_ARGON,WIN_BACKGROUND_TICK,0);
        if (window_active && (key==KEY_TASKS || chooser)) {
            if (help_open) dismiss_help();
            if (window_request(WIN_MENU,(void *)(u16)key)!=DN_UNHANDLED) {
                dialog_step(); ui_present(); panel_present(); continue;
            }
        }
        if ((alarm_state.personal || alarm_state.armed || alarm_state.ringing || alarm_state.missed) && alarm_state.tick != clock_seconds)
            if (module_call(MOD_DIAGNOSTICS, DIAG_RING, 0) == DN_DONE)
                submit_line(rewritten);
        if (help_open) {
            if (key == KEY_ESCAPE || key == KEY_ENTER || key == KEY_HELP || key == KEY_WINDOW_ABORT)
                dismiss_help();
            else if (key == KEY_RIGHT || key == KEY_LEFT || key == KEY_UP || key == KEY_DOWN)
                module_call(MOD_HELP, key, 0);
            else if (window_active && window_app == MOD_ARGON)
                module_call(MOD_ARGON, WIN_BACKGROUND_TICK, 0);
            ui_present();
            continue;
        }
        if (key == KEY_HELP) {
            show_help();
            continue;
        }
        if (!window_active && native_capture == NATIVE_MANUAL && key && key != KEY_ESCAPE && key != KEY_CONSOLE) {
            if (key == KEY_APP_LANGUAGE)
                module_call(MOD_NATIVE, NATIVE_RETURN_INPUT, 0);
            else
                native_key = key;
            key = KEY_NONE;
        }
        if ((!window_active || window_active == WIN_BACKGROUND) && key >= KEY_TALK_UP && key <= KEY_OPS_DOWN) {
            ui_scroll(key >= KEY_OPS_UP, (key & 1) ? 1 : -1);
            key = KEY_NONE;
        }
        if (window_active == WIN_MANUAL || (window_active && key == KEY_WINDOW_ABORT)) {
            window_request(WIN_STEP, (void *)(u16)key);
            dialog_step();
        } else if (!resource_tests_step(key)) {
            if (key == KEY_CONSOLE) {
                if (tool_mode)
                    module_call(tool_mode == TOOL_EDIT ? MOD_EDITOR : MOD_TOOLS, TOOL_ESCAPE, 0);
                dialog_cancel();
                diagnostic ^= 1;
                ui_line(diagnostic ? "Аварийная консоль. Введите память."
                                   : "Диалог восстановлен.");
            } else if (key) {
                editor_step(key);
                if (help_open)
                    continue;
            }
            if (!diagnostic)
                dialog_step();
            if (!diagnostic && tool_mode && tool_mode != TOOL_EDIT)
                module_call(MOD_TOOLS, TOOL_TICK, 0);
            if (window_active >= WIN_LANGUAGE)
                window_request(WIN_STEP, 0);
        }
        const char *status = alarm_state.ringing ? "Будильник!" : diagnostic ? "Аварийная консоль" : dialog_status();
        if (old_clock != rtc_now || old_clock_elapsed != clock_elapsed ||
            old_language != language || old_status != status) {
            old_language = language;
            old_clock_elapsed = clock_elapsed;
            old_clock = rtc_now;
            old_status = status;
            ui_status(status, rtc_now);
        }
        panel_present();
        ui_present();
    }
}
