/* The state belongs to the kernel. Diagnostic overlays can be evicted. */
#include "alarm.h"
#include "personal.h"
#include "correction.h"

/* Store only an index. Never replay free text or keep an overlay pointer. */
static const char *const jobs[] = {
    "", "запусти калькулятор", "запусти обучение", "запусти аргон",
    "открой настройки", "выведи программы", "покажи диски", "покажи время"
};
#include "tools_ui.h"
#include "system_tools.h"

/* Extract hour and minute separately. PDP-11 GCC truncates a 32-bit
   right shift by 8 to the low word when narrowing its result to u16. */
static u16 alarm_time(void)
{
    u16 hour = rtc_now >> 16;
    u8 minute = rtc_now >> 8;
    return (hour << 8) | minute;
}

static void silence(void)
{
    if (alarm_state.audible) {
        MMIO16(PIT_CONTROL) = 0266;
        MMIO16(PIT_MIXER) = 0264;
        alarm_state.audible = 0;
    }
}

static void drop_job(u8 index)
{
    Alarm *a = &alarm_state;
    --a->armed;
    for (; index < a->armed; ++index)
        a->queue[index] = a->queue[index + 1];
}

static void show_time(u16 time)
{
    if ((time >> 8) < 10) ui_put('0');
    ui_number(time >> 8);
    ui_put(':');
    if ((u8)time < 10) ui_put('0');
    ui_number((u8)time);
}

static u8 available(void)
{
    return !diagnostic && !help_open && !window_active && !editor_busy() &&
           dialog_status() == dialog_ready;
}

static u16 alarm_tick(void)
{
    u16 result = DN_OK;
    Alarm *a = &alarm_state;
    a->tick = clock_seconds;
    if (a->missed && available()) {
        ui_text("Пропущено действий: ");
        ui_number(a->skipped);
        ui_text(". Последнее в ");
        show_time(a->missed_at);
        ui_text(" - ");
        ui_line(jobs[a->missed]);
        a->missed = a->skipped = 0;
    }
    if (a->armed && !clock_elapsed) {
        u16 now = alarm_time();
        u8 due = ALARM_LIMIT;
        for (u8 i = 0; i < a->armed; ++i) {
            AlarmJob *job = &a->queue[i];
            if (job->target != now) job->wait_next = 0;
            else if (!job->wait_next) due = i;
        }
        if (due != ALARM_LIMIT) {
            u8 action = a->queue[due].action;
            drop_job(due);
            a->ringing = 1;
            a->stop = clock_seconds + 6;
            ui_line("Будильник! Наступило заданное время.");
            if (action) {
                if (!available()) {
                    ui_line("Действие пропущено. Диалог занят.");
                    a->missed_at = now;
                    a->missed = action;
                    if (a->skipped < 255) ++a->skipped;
                } else {
                    text_copy(rewritten, jobs[action], LINE_MAX+1);
                    ui_text("По времени: ");
                    ui_line(rewritten);
                    result = DN_DONE;
                }
            }
        }
    }
    if (a->personal && !coaching && !safe_mode && !clock_elapsed && !a->ringing && available() && !result) {
        u16 rc=module_call(MOD_DAY,PERSON_TICK,0);
        if (rc==DN_DONE) { a->ringing=1; a->stop=clock_seconds+6; }
        if (!a->personal) module_drop(MOD_DAY);
    }
    if (!a->ringing) return result;
    silence();
    if ((i16)(clock_seconds - a->stop) >= 0)
        a->ringing = 0;
    else if (system_sound && !((clock_seconds ^ a->stop) & 1)) {
        /* VI53, same channel and mixer as the presentation chime. */
        MMIO16(PIT_CONTROL) = 0266;
        MMIO16(0161014) = 230;
        MMIO16(0161014) = 8;
        MMIO16(PIT_MIXER) = 0234;
        MMIO16(0161024) = 12;
        a->audible = 1;
    }
    return result;
}

static u8 two_digits(const char *s)
{
    if (*s < '0' || *s > '9' || s[1] < '0' || s[1] > '9') return 255;
    return (*s - '0') * 10 + s[1] - '0';
}

static void alarm_command(const char *s, u16 op)
{
    Alarm *a = &alarm_state;
    if ((op == DIAG_REMOVE_ALARM && !*s) ||
        (op == DIAG_ALARM && (tool_word(s, "отмена") || tool_word(s, "выключи")))) {
        silence();
        a->armed = a->ringing = 0;
        ui_line("Будильник выключен.");
        return;
    }
    if (*s) {
        const char *t = tool_arg(s, "на");
        if (t) s = t;
        if (text_length(s) < 5 || (s[5] && s[5] != ' ') || s[2] != ':' || two_digits(s) >= 24 || two_digits(s+3) >= 60) {
            ui_line("Введите время от 00:00 до 23:59. Пример: Будильник на 07:30");
            return;
        }
        const char *tail = s+5;
        while (*tail == ' ') ++tail;
        u8 job = 0;
        if (*tail) {
            for (job = 1; job < sizeof(jobs)/sizeof(*jobs); ++job)
                if (tool_word(tail, jobs[job])) break;
            if (job == sizeof(jobs)/sizeof(*jobs)) {
                ui_line("Пример: Будильник на 07:30 запусти калькулятор");
                ui_line("Допустимые действия после времени");
                for (u8 i = 1; i < sizeof(jobs)/sizeof(*jobs); ++i) ui_line(jobs[i]);
                return;
            }
        }
        u16 target = ((u16)two_digits(s) << 8) | two_digits(s+3);
        u8 i = 0;
        while (i < a->armed && a->queue[i].target != target) ++i;
        if (op == DIAG_REMOVE_ALARM) {
            if (job || i == a->armed) {
                ui_line("Такого будильника нет.");
                return;
            }
            drop_job(i);
            ui_line("Будильник на это время отменён.");
        } else {
            if (clock_elapsed) {
                ui_line("Сначала установите время в настройках системы.");
                return;
            }
            if (op == DIAG_ADD_ALARM) {
                if (i < a->armed) {
                    ui_line("Это время уже занято. Сначала отмените будильник.");
                    return;
                }
                if (a->armed == ALARM_LIMIT) {
                    ui_line("В очереди уже 4 будильника.");
                    return;
                }
            } else if (i == a->armed) {
                /* Keep the old set/replace semantics for the primary alarm. */
                i = 0;
            }
            silence();
            a->ringing = 0;
            if (i == a->armed) ++a->armed;
            a->queue[i] = (AlarmJob){target, job, target == alarm_time()};
        }
    }
    if (!a->armed) {
        ui_line(a->ringing ? "Будильник звонит." : "Будильник выключен. Пример: Будильник на 07:30");
        return;
    }
    u16 now = alarm_time();
    u8 listed = 0;
    for (u8 n = 0; n < a->armed; ++n) {
        u16 first = 0xffff;
        u8 index = 0;
        for (u8 i = 0; i < a->armed; ++i) {
            u16 t = a->queue[i].target;
            if (t <= now) t |= 0x2000;
            if (!(listed & (1 << i)) && t < first) {
                index = i;
                first = t;
            }
        }
        listed |= 1 << index;
        AlarmJob *entry = &a->queue[index];
        ui_text("Будильник на ");
        show_time(entry->target);
        ui_line(entry->target <= now ? " завтра." : " сегодня.");
        if (entry->action) {
            ui_text("Действие: ");
            ui_line(jobs[entry->action]);
        }
    }
    ui_line("Для запуска оставьте диалог свободным.");
    if (!system_sound) ui_line("Звук отключён в настройках.");
}
