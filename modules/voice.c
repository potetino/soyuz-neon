/* One plain TCP connection on the stock ARGON AT modem. No XRX/PLAY access.
   Only complete, validated lines may reach the foreground dialogue. */
#include "voice.h"
#include "alarm.h"
#include "desk.h"
#include "dialogue.h"
#include "expansion.h"
#include "keyboard.h"
#include "native.h"
#include "panel.h"
#include "tools_ui.h"

enum { RX_READY = 1, TX_READY = 2, DCD = 4, COMMAND = 010 };
#define STATE ARGON_PORT(4)
#define FRAME_SIZE (29 + 2 * LINE_MAX)
static char rx[FRAME_SIZE + 1], tx[40], session[8];
static u8 used, sent, count, linked, discard, last_size;
static u16 started;
static u32 last;
static u8 payload[LINE_MAX], accepted[LINE_MAX];

static void stop(void)
{
    if (voice_active) {
        ARGON_PORT(3) = 3;
        voice_active = panel.network = 0;
    }
}

static void hex(char *p, u32 value, u8 n)
{
    while (n) {
        p[--n] = "0123456789ABCDEF"[value & 15];
        value >>= 4;
    }
}

static u8 number(const char *p, u8 n, u32 *out)
{
    u32 v = 0;
    while (n--) {
        u8 c = *p++;
        if (c >= '0' && c <= '9') c -= '0';
        else if (c >= 'A' && c <= 'F') c -= 'A' - 10;
        else return 0;
        v = (v << 4) | c;
    }
    *out = v;
    return 1;
}

static void answer(const char *word, u32 id)
{
    count = text_length(word);
    memcpy(tx, word, count);
    tx[count++] = ' ';
    memcpy(tx + count, session, 8);
    count += 8;
    tx[count++] = ' ';
    u8 width = id ? 8 : 2;
    hex(tx + count, id ? id : LINE_MAX, width);
    count += width;
    tx[count++] = 10;
    sent = 0;
}

static u8 valid_address(const char *s)
{
    for (u8 i = 0; i < 4; i++) {
        u16 part = 0;
        u8 digits = 0;
        while (*s >= '0' && *s <= '9') {
            if (++digits > 3) return 0;
            part = part * 10 + (*s++ - '0');
        }
        if (!digits || part > 255 || (i < 3 && *s++ != '.')) return 0;
    }
    return !*s;
}

static void command(const char *s)
{
    if (tool_word(s, "выкл")) {
        stop();
        ui_line("Голос выключен.");
        return;
    }
    if (!valid_address(s)) {
        ui_line("Введите голос 192.168.1.20 или голос выкл.");
        return;
    }
    if (parked_argon || transfer_active || dialog_status() != dialog_ready) {
        ui_line("Завершите диалог и закройте окно АРГОН.");
        return;
    }
    if (!argon_detected() || ARGON_PORT(9) < 3 || !(ARGON_PORT(10) & 2)) {
        ui_line("Модем АРГОН не найден.");
        return;
    }
    stop();
    if ((STATE & (COMMAND | DCD)) != COMMAND) {
        ui_line("Модем АРГОН занят.");
        return;
    }
    ARGON_PORT(3) = 3;
    linked = sent = used = discard = 0;
    last = 0;
    memcpy(tx, "ATDT", 4);
    count = text_length(s);
    memcpy(tx + 4, s, count);
    memcpy(tx + 4 + count, ":8765\r", 6);
    count += 10;
    started = clock_seconds;
    voice_active = 1;
    ui_line("Голос. Подключаюсь к телефону...");
}

/* Only printable ASCII and Russian CP866. In particular no CR, ESC or DEL. */
static u8 decode(u32 *id)
{
    u32 n, v;
    if (used < 31 || memcmp(rx, "V1 ", 3) || memcmp(rx+3, session, 8) ||
        rx[11]!=' ' || rx[20]!=' ' || rx[23]!=' ' || rx[used-5]!=' ' ||
        !number(rx+12, 8, id) || !*id || !number(rx+21, 2, &n) ||
        !n || n > LINE_MAX || used != 29 + 2*n ||
        !number(rx+used-4, 4, &v) || v != crc16(CRC_START, rx, used-5))
        return 0;
    for (u8 i = 0; i < n; i++) {
        if (!number(rx + 24 + 2*i, 2, &v) || v < 32 || v == 127 ||
            (v >= 0xb0 && v < 0xe0) || v > 0xf1) return 0;
        payload[i] = v;
    }
    return n;
}

static void frame(void)
{
    u32 id;
    u8 size = decode(&id);
    if (!size) return;
    if (id == last) {
        if (last_size == size && !memcmp(payload, accepted, size)) answer("ACK", id);
        return;
    }
    if (id != last + 1) return;
    keyboard_sample();
    if (editor_busy() || help_open || group_wait || ui_journal_open() ||
        dialog_status() != dialog_ready || keyboard_queue.dropped ||
        keyboard_queue.take != keyboard_queue.put) {
        answer("BUSY", id);
        return;
    }
    /* Redrawing samples the physical keyboard. Drain complete FIFO batches
       before the only redraw, so even an Enter cannot split the phrase. */
    for (u8 i = 0; i < size;) {
        u8 batch = size - i;
        if (batch > 31) batch = 31;
        for (u8 j = 0; j < batch; ++j) keyboard_enqueue(payload[i++]);
        while (batch--) editor_insert(keyboard_dequeue());
    }
    editor_redraw();
    last = id;
    last_size = size;
    memcpy(accepted, payload, size);
    answer("ACK", id);
}

static void tick(void)
{
    if (window_active || parked_argon || native_capture || tool_mode ||
        diagnostic || safe_mode || transfer_active || resource_tests_active()) {
        stop();
        return;
    }
    for (u8 i = 0; i < 32; ++i) {
        u8 state = STATE;
        if (linked && (state & (DCD | COMMAND)) != DCD) {
            stop();
            ui_line("Голос. Связь закрыта.");
            return;
        }
        if (sent < count) {
            if (!(state & TX_READY)) break;
            ARGON_PORT(7) = tx[sent++];
        } else if (state & RX_READY) {
            u8 c = ARGON_PORT(5);
            if (c == 10 || (!linked && c == 13)) {
                rx[used] = 0;
                if (!linked) {
                    if (tool_word(rx, "error") || tool_word(rx, "no carrier")) {
                        stop();
                        ui_line("Голос. Нет связи. Проверьте адрес и сеть.");
                        return;
                    }
                } else if (!discard && used) frame();
                discard = used = 0;
            } else if (used < FRAME_SIZE) rx[used++] = c;
            else discard = 1;
        } else {
            /* Drain command echo and CONNECT before advertising readiness. */
            if (!linked && (state & (DCD | COMMAND)) == DCD) {
                linked = panel.network = 1;
                used = discard = 0;
                hex(session, clock_ticks(), 8);
                answer("READY", 0);
                ui_line("Голос подключён. ВК вводит фразу, АР2 стирает.");
            }
            break;
        }
    }
    if (!linked && (u16)(clock_seconds - started) >= 20) {
        stop();
        ui_line("Голос. Истекло время подключения.");
    }
}

u16 module_main(u16 op, void *arg)
{
    if (op == VOICE_COMMAND) command(arg);
    else if (op == VOICE_RELEASE) stop();
    else if (voice_active) tick();
    return DN_OK;
}
