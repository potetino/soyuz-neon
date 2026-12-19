#include "music.h"
#include "sdk_io.h"
#include "argon_net.h"
#include "desk.h"
#include "abi.h"
#include "expansion.h"
#include "panel.h"
#include "v2_file.h"
#include "system_tools.h"
#include "tools_ui.h"
#include "window.h"

#define PORT(n) ARGON_PORT(n)
#define YM(n) PORT(16 + (n))
#define DCD 4
#define CAP_CHANNEL 010
#define XSTAT PORT(14)
#define XRX PORT(15)
#define X_RX_READY 1
#define X_TX_READY 2
#define X_ERROR 010
#define PLAY_SERVICE 2
#define PLAY_CHUNK 240

enum PlayCommand {
    PLAY_IDLE, PLAY_LOAD, PLAY_DATA, PLAY_END, PLAY_START, PLAY_STOP,
    PLAY_UNLOAD = 013, PLAY_LOOP = 014, PLAY_ACTIVE = 255
};

static u8 found, note, tx_pos, tx_size, rx_size, next_row, connected, dialing;
static u16 deadline, dial_start;
static char tx[LINE_MAX + 8], rx[WINDOW_INSIDE + 1], history[5][WINDOW_INSIDE + 1];
static const char *message, *network_message;
#define net_busy transfer_active
static u8 net_notice, host_pending;
static u16 host_deadline;
static char current_song[NAME_CAP];
static u8 song_device;
static void log_line(void)
{
    if (!rx_size) return;
    rx[rx_size] = 0;
    /* Older clock responders label their replies MAC. Accept both on the wire. */
    if (rx_size == 29 && !memcmp(rx, "MAC ", 4)) memcpy(rx, "EVM", 3);
    if (host_pending && rx_size >= 4 && !memcmp(rx, "EVM ", 4)) {
        char line[30];
        host_pending = 0;
        text_copy(line, rx, sizeof(line));
        net_notice = rx_size == 29 && !module_call(MOD_ARGON_NET, NET_HOST, line);
        network_message = net_notice ? "" : " Неверный ответ часов ЭВМ.";
    }
    if (rx_size == 29 && !memcmp(rx, "EVM ", 4)) memcpy(rx, "ЭВМ", 3);
    text_copy(history[next_row], rx, sizeof(rx));
    next_row = (next_row + 1) % 5;
    rx_size = 0;
}

static u16 transmit(const char *prefix, const char *s, u8 network)
{
    if (tx_size || dialing || (network != connected)) return DN_BUSY;
    u16 n = text_length(prefix), length = text_length(s);
    if (n + length + 2 > sizeof(tx)) return DN_INVALID;
    memcpy(tx, prefix, n);
    memcpy(tx + n, s, length);
    n += length;
    tx[n++] = 13;
    if (network) tx[n++] = 10;
    tx_size = n;
    tx_pos = 0;
    if (*prefix == 'A' && prefix[2] == 'D') {
        dialing = 1;
        dial_start = clock_seconds;
    }
    return DN_OK;
}

static u8 song[SECTOR_BYTES];
static u16 song_id, song_crc, expected_crc, cached;
static u32 song_size, song_at, song_tick, song_due;
static u16 song_start, shown_at;
static u8 continuous, validating, play_phase, play_waiting;
static u8 reply[4], reply_status;
static u16 reply_at, play_deadline;

/* XTX shares the address of XSTAT. Write with MOVB and avoid read-modify-write. */
static inline void play_byte(u8 byte)
{
    __asm__ volatile ("movb %0,*%1" :: "r"((u16)byte), "i"(SHARED_SLOT + 2 * 14) : "memory");
}

static void play_frame(u8 command, const u8 *bytes, u8 count)
{
    play_byte(PLAY_SERVICE);
    play_byte(command);
    play_byte(count);
    play_byte(0);
    for (u8 i = 0; i < count; ++i) {
        play_byte(bytes[i]);
        if (!(i & 63))
            keyboard_sample();
    }
}

static void play_phase_set(u8 phase)
{
    play_phase = phase;
    play_waiting = 0;
    play_deadline = clock_seconds + (phase == PLAY_END ? 18 : 4);
}

static void play_cancel(void)
{
    if (!play_phase)
        return;
    /* This window owns the framed channel. A reset discards only pending frames. */
    XRX = 1;
    for (u16 left = 4096; left; --left) {
        if (XSTAT & X_TX_READY) {
            play_frame(0100 | PLAY_STOP, 0, 0);
            play_frame(0100 | PLAY_UNLOAD, 0, 0);
            break;
        }
        if (!(left & 63))
            keyboard_sample();
    }
    play_ended=play_phase = play_waiting = 0;
    reply_at = 0;
}

static void quiet(void)
{
    continuous = 0;
    current_song[0] = 0;
    play_cancel();
    YM(8) = 0;
    YM(9) = 0;
    YM(10) = 0;
    song_size = note = validating = 0;
    panel.playing = 0;
}

static u16 open_song(const char *s)
{
    MusicFile file;
    const char *tail = tool_name(s, file.name);
    if (!tail || *tail) return DN_INVALID;
    file.play = (PORT(10) & CAP_CHANNEL) != 0;
    u16 type = module_call(MOD_MUSIC, MUSIC_OPEN, &file);
    if (type != MUSIC_PSG && type != MUSIC_PLAY) return type;
    song_id = file.id;
    song_device = file.device;
    expected_crc = file.crc;
    song_crc = CRC_START;
    song_size = file.bytes;
    song_at = 0;
    if (type == MUSIC_PSG) {
        validating = 1;
    } else {
        XRX = 1;
        reply_at = 0;
        play_phase_set(PLAY_LOAD);
    }
    return DN_OK;
}

static u16 song_block(void)
{
    u32 size = song_size - song_at;
    cached = size > SECTOR_BYTES ? SECTOR_BYTES : (u16)size;
    VolumeRequest file = {.id = song_id, .offset = song_at, .count = cached,
                          .buffer = abi_mailbox.buffer.bytes};
    u16 status = volume_on(song_device, V2_READ, &file);
    if (status || file.count != cached) return status ? status : DN_IO;
    memcpy(song, file.buffer, cached);
    return DN_OK;
}

static u16 next_byte(u8 *out)
{
    if (song_at >= song_size) return DN_FORMAT;
    u16 index = (u16)song_at & (SECTOR_BYTES - 1);
    if (!index) {
        u16 status = song_block();
        if (status) return status;
    }
    *out = song[index];
    ++song_at;
    return DN_OK;
}

static u16 play_reply(u16 count)
{
    if (reply[0] != PLAY_SERVICE)
        return DN_OK;
    if (reply[1] == 0301 && play_phase == PLAY_ACTIVE)
        return DN_DONE;
    if (!play_waiting || reply[1] != (0200 | play_phase))
        return DN_OK;
    if (!count)
        return DN_FORMAT;
    if (reply_status)
        return reply_status == 010 ? DN_FORMAT : DN_IO;
    switch (play_phase) {
    case PLAY_LOAD: play_phase_set(PLAY_DATA); break;
    case PLAY_DATA:
        if (song_at < song_size) {
            play_phase_set(PLAY_DATA);
        } else {
            if (song_crc != expected_crc) return DN_CRC;
            play_phase_set(PLAY_END);
        }
        break;
    case PLAY_END: play_phase_set(PLAY_LOOP); break;
    case PLAY_LOOP: play_phase_set(PLAY_START); break;
    case PLAY_START:
        play_phase_set(PLAY_ACTIVE);
        song_size = 0;
        panel.playing = 1;
        message = " Воспроизведение через PLAY.";
        break;
    }
    return DN_OK;
}

static u16 play_poll(void)
{
    for (u8 budget = 48; budget && (XSTAT & X_RX_READY); --budget) {
        u8 byte = XRX;
        if (reply_at < sizeof(reply))
            reply[reply_at] = byte;
        else if (reply_at == sizeof(reply))
            reply_status = byte;
        if (++reply_at < sizeof(reply))
            continue;
        u16 count = reply[2] | ((u16)reply[3] << 8);
        if (count > 1024)
            return DN_FORMAT;
        if (reply_at == sizeof(reply) + count) {
            reply_at = 0;
            u16 status = play_reply(count);
            if (status) return status;
        }
    }
    return DN_OK;
}

static u16 play_transfer(void)
{
    if (net_busy) return DN_OK;
    if (play_ended) { play_ended=0; return DN_DONE; }
    u16 status = play_poll();
    if (status)
        return status;
    if (XSTAT & X_ERROR)
        return DN_IO;
    if (play_phase == PLAY_ACTIVE)
        return DN_OK;
    if ((i16)(clock_seconds - play_deadline) >= 0)
        return DN_TIMEOUT;
    if (play_waiting || !(XSTAT & X_TX_READY))
        return DN_OK;
    if (play_phase == PLAY_LOAD) {
        u8 length[4] = {song_size, song_size >> 8, song_size >> 16, song_size >> 24};
        play_frame(PLAY_LOAD, length, sizeof(length));
    } else if (play_phase == PLAY_DATA) {
        u16 offset = (u16)song_at & (SECTOR_BYTES - 1);
        if (!offset) {
            status = song_block();
            if (status) return status;
            song_crc = crc16(song_crc, song, cached);
        }
        u16 count = cached - offset;
        if (count > PLAY_CHUNK) count = PLAY_CHUNK;
        play_frame(PLAY_DATA, song + offset, count);
        song_at += count;
    } else if (play_phase == PLAY_LOOP) {
        u8 loop = 0;
        play_frame(PLAY_LOOP, &loop, 1);
    } else {
        play_frame(play_phase, 0, 0);
    }
    play_waiting = 1;
    return DN_OK;
}

static u16 play_song(void)
{
    if (validating) {
        u16 status = song_block();
        if (status) return status;
        if (!song_at) {
            if (memcmp(song, "PSG\032", 4)) return DN_FORMAT;
            i16 hz = song[4] >= 10 && song[5] ? song[5] : 50;
            /* Exact 2 MHz / hz in two 16-bit divisions, including rates below 31 Hz. */
            song_tick = ((u32)(31250 / hz)<<6) + ((31250 % hz)<<6) / hz;
        }
        song_crc = crc16(song_crc, song, cached);
        song_at += cached;
        if (song_at < song_size) return DN_OK;
        if (song_crc != expected_crc) return DN_CRC;
        song_at = 0;
        status = song_block();
        if (status) return status;
        song_at = PSG_HEADER;
        validating = 0;
        song_due = clock_ticks();
        panel.playing = 1;
    }
    if ((long)(clock_ticks() - song_due) < 0) return DN_OK;
    for (u8 work = 0; work < 32; ++work) {
        u8 reg, value;
        if (song_at == song_size) return DN_DONE;
        u16 status = next_byte(&reg);
        if (status) return status;
        if (reg == 0xfd) return DN_DONE;
        if (reg == 0xff) { song_due += song_tick; return DN_OK; }
        status = next_byte(&value);
        if (status) return status;
        if (reg == 0xfe) {
            song_due += song_tick * (4u * value);
            return DN_OK;
        }
        if (reg < 14) YM(reg) = value;
    }
    return DN_OK;
}

static void hangup(void)
{
    PORT(3) = 3;
    tx_size = tx_pos = connected = dialing = 0;
    rx_size = 0;
    host_pending = 0;
    panel.network = net_busy;
}

static u16 start_song(const char *path)
{
    if (!system_sound) { message = " Звук выключен в ОС."; return DN_BUSY; }
    quiet();
    u16 status = open_song(path);
    if (status == DN_UNSUPPORTED) {
        message = " Нет поддержки PLAY.";
        return DN_BUSY;
    }
    if (status) return status;
    tool_name(path, current_song);
    message = play_phase ? " Загрузка файла в АРГОН." : " Воспроизведение PSG.";
    return DN_BUSY;
}

static u16 pick(MusicChoice *choice)
{
    u16 status = module_call(MOD_MUSIC, MUSIC_PICK, choice);
    if (choice->play == MUSIC_STOP) {
        quiet();
        message = "";
    } else if (choice->play) {
        status = start_song(choice->name);
        if (choice->play == 2 && status == DN_FORMAT) {
            continuous = 2; /* Defer invalid headers to the next scheduler pass. */
            return DN_BUSY;
        }
        continuous = choice->play == 2 && song_size;
    }
    return status;
}

static u16 command(const char *s)
{
    if (!found) return DN_BUSY;
    const char *path = tool_arg(s, "играй");
    if (!path) path = tool_arg(s, "play");
    if (path) return start_song(path);
    if (tool_word(s, "музыка") || tool_word(s, "music")) {
        if (!system_sound) { message = " Звук выключен в ОС."; return DN_BUSY; }
        quiet();
        note = 1;
        deadline = clock_quarters;
        message = " Мелодия YM2149";
        return DN_BUSY;
    }
    if (tool_word(s, "стоп") || tool_word(s, "stop")) {
        quiet(); message = " Музыка остановлена."; return DN_BUSY;
    }
    if (tool_word(s, "отключись") || tool_word(s, "hangup")) {
        hangup(); network_message = " Соединение закрыто."; return DN_BUSY;
    }
    if (tool_word(s, "модем") || tool_word(s, "modem")) {
        if (connected) {
            network_message = " Сначала закройте TCP.";
            return DN_BUSY;
        }
        network_message = " Ответ модема";
        u16 status = transmit("ATI", "", 0);
        return status ? status : DN_BUSY;
    }
    const char *arg = tool_arg(s, "connect");
    if (!arg) arg = tool_arg(s, "соединись");
    if (arg) {
        if (!*arg) return DN_INVALID;
        for (const char *p = arg; *p; ++p)
            if ((*p < '0' || *p > '9') && *p != '.' && *p != ':') return DN_INVALID;
        if (connected) {
            network_message = " Уже подключено. Введите Отключись.";
            return DN_BUSY;
        }
        u16 status = transmit("ATDT", arg, 0);
        if (!status) network_message = " Открываю соединение...";
        return status ? status : DN_BUSY;
    }
    if (tool_word(s, "время с эвм")) {
        if (!connected) {
            network_message = " Сначала соединитесь с ЭВМ.";
            return DN_BUSY;
        }
        u16 status = transmit("", "TIME", 1);
        if (status) return status;
        host_pending = 1;
        host_deadline = clock_seconds + 10;
        network_message = " Запрос времени с ЭВМ...";
        return DN_BUSY;
    }
    arg = tool_arg(s, "send");
    if (!arg) arg = tool_arg(s, "отправь");
    if (arg) return transmit("", arg, 1);
    return DN_UNHANDLED;
}

static u16 step(void)
{
    static const u16 period[] = {418,332,279,209,249,279,332,418};
    /* PLAY runs on the card. Only look for completion at the panel cadence
       when idle. Uploads, PSG timing and live network traffic stay unthrottled. */
    static u16 poll_tick;
    if ((!play_phase || play_phase == PLAY_ACTIVE) && !song_size && !note &&
        !connected && !dialing && !tx_size && !net_busy && !host_pending) {
        u16 now = clock_panel_tick();
        if (now == poll_tick) return DN_OK;
        poll_tick = now;
    }
    u8 redraw = 0;
    if (net_busy && module_call(MOD_ARGON_NET, NET_STEP, 0)) {
        net_busy = 0;
        panel.network = connected;
        redraw = 1;
    }
    if (host_pending && (i16)(clock_seconds - host_deadline) >= 0) {
        host_pending = 0;
        network_message = " ЭВМ не ответила вовремя.";
        redraw = 1;
    }
    if (play_phase || song_size || continuous == 2) {
        u8 was_playing = panel.playing;
        u16 status = continuous == 2 ? DN_FORMAT : play_phase ? play_transfer() : play_song();
        if (status) {
            u8 next = continuous && (status == DN_DONE || status == DN_FORMAT || status == DN_CRC);
            message = play_phase ?
                (status == DN_DONE ? "Файл PLAY доигран." : "Ошибка файла или связи с PLAY.") :
                (status == DN_DONE ? "Файл PSG доигран." : "Ошибка файла PSG или CRC.");
            quiet();
            if (next) {
                MusicChoice choice = {.key = status == DN_DONE ? MUSIC_ADVANCE : MUSIC_SKIP};
                if (pick(&choice) != DN_BUSY) message = " Нет доступных треков.";
            }
        }
        if (panel.playing && !was_playing) song_start = shown_at = clock_seconds;
        if (panel.playing && shown_at != clock_seconds) {
            shown_at = clock_seconds;
            module_call(MOD_MUSIC, MUSIC_TIME, (void *)(shown_at - song_start));
        }
        redraw |= status || was_playing != panel.playing;
    }
    if (note && (i16)(clock_quarters - deadline) >= 0) {
        if (note > sizeof(period)/sizeof(period[0])) {
            quiet(); message = " Мелодия завершена."; redraw = 1;
        } else {
            u16 value = period[note++ - 1];
            YM(0) = value;
            YM(1) = value >> 8;
            YM(7) = 076;
            YM(8) = 13;
            panel.playing = 1;
            deadline = clock_quarters + 1;
        }
    }
    for (u8 i = 0; i < 32; ++i) {
        u8 state = PORT(4);
        if ((state & 2) && tx_size) {
            PORT(7) = tx[tx_pos++];
            if (tx_pos == tx_size) tx_size = 0;
        }
        if (!(state & 1)) {
            if (!tx_size) break;
            continue;
        }
        u8 ch = PORT(5);
        if (ch == 13 || ch == 10) {
            if (rx_size) {
                if (dialing && (tool_word(rx, "no carrier") || tool_word(rx, "error"))) {
                    dialing = 0;
                    network_message = " Соединение не установлено.";
                }
                log_line(); redraw = 1;
            }
        } else {
            rx[rx_size++] = ch >= 32 && ch < 127 ? ch : '.';
            rx[rx_size] = 0;
            if (rx_size == WINDOW_INSIDE) log_line();
            redraw = 1;
        }
    }
    u8 link = !!(PORT(4) & DCD);
    if (link != connected) {
        connected = link;
        panel.network = link || net_busy;
        if (!link) {
            if (host_pending) net_notice = 0;
            host_pending = 0;
        }
        dialing = 0;
        network_message = link ? " TCP соединение открыто." : " TCP соединение закрыто.";
        redraw = 1;
    }
    if (dialing && (u16)(clock_seconds - dial_start) >= 20) {
        hangup(); network_message = " Соединение не установлено."; redraw = 1;
    }
    return redraw ? DN_BUSY : DN_OK;
}

/* Capture the caller's resident line before setting up the overlay requests.
   Keep this out of the dispatcher to avoid PDP-11 GCC deferring the indirect
   stack load across an aggregate initializer's implicit memset. */
static __attribute__((noinline)) u16 app_line(const char *line)
{
    MusicChoice choice = {.line = line};
    if (!found) return DN_UNHANDLED;
    if (host_pending) {
        if (tool_word(choice.line, "отмена")) {
            host_pending = 0;
            network_message = " Запрос отменён.";
        }
        return DN_BUSY;
    }
    NetCommand net = {.line = choice.line, .playing = !!((play_phase!=PLAY_ACTIVE && (play_phase || song_size)) || reply_at || note)};
    u16 status = module_call(MOD_ARGON_NET, NET_LINE, &net);
    net_notice = status == DN_BUSY;
    net_busy = net.active;
    panel.network = connected || net_busy;
    if (status != DN_UNHANDLED) return status;
    status = pick(&choice);
    return status == DN_UNHANDLED ? command(choice.line) : status;
}

u16 module_main(u16 op, void *arg)
{
    switch (op) {
    case ARGON_SDK: {
        SdkPort *p=arg;
        if (!found || net_busy || host_pending) return DN_BUSY;
        if (p->index==SDK_LINK) p->result=connected;
        else if (p->index==SDK_RECV)
            text_copy(p->line,history[(next_row+4)%5],sizeof(p->line));
        else if (p->index==SDK_SEND) return transmit("",p->line,1);
        else if (p->index==SDK_MUSIC) {
            if (!p->line[0]) quiet();
            else {
                if (!system_sound || song_size || play_phase || note) return DN_BUSY;
                u16 st=start_song(p->line);
                if (st!=DN_BUSY) return st;
                if (!song_size && !play_phase) return DN_UNSUPPORTED;
            }
        } else if (song_size || play_phase || note) return DN_BUSY;
        return DN_OK;
    }
    case WIN_OPEN: {
        u8 present = argon_detected();
        found = present && PORT(9) >= 3 && (PORT(10) & 3) == 3;
        panel.argon = found ? PANEL_READY : present ? PANEL_FOUND : PANEL_ABSENT;
        network_message = "";
        message = found ? " АРГОН найдена." : " Карта АРГОН не найдена.";
        return found ? module_call(MOD_MUSIC, MUSIC_LOAD, (void *)(PORT(10) & CAP_CHANNEL)) : DN_OK;
    }
    case WIN_DRAW: {
        window_row(3, message, UI_REPLY, -1);
        if (!found) return DN_OK;
        MusicView view = {.connected = connected, .dialing = dialing,
                          .log = !!(history[0][0] || rx_size),
                          .busy = net_busy || host_pending, .playing = panel.playing, .continuous = continuous};
        text_copy(view.song, current_song, sizeof(view.song));
        module_call(MOD_MUSIC, MUSIC_DRAW, &view);
        if (net_notice) module_call(MOD_ARGON_NET, NET_DRAW, 0);
        else window_row(18, network_message, UI_REPLY, -1);
        if (view.log) {
            for (u8 i = 0; i < 5; ++i)
                window_row(19+i, history[(next_row+i)%5], UI_REPLY, -1);
            if (rx_size) window_row(23, rx, UI_REPLY, -1);
        }
        return DN_OK;
    }
    case WIN_APP_LINE: return app_line(((const WindowLine *)arg)->line);
    case WIN_BACKGROUND_TICK: return found ? step() : DN_OK;
    case WIN_EVENT: {
        WindowEvent *e = arg;
        u8 key = e->key;
        if (key == KEY_ESCAPE) return DN_DONE;
        if (!found) return DN_OK;
        if (net_busy || host_pending) return step();
        if ((e->button & 040) && (e->row == 15 || e->row == 24)) {
            /* PDP-11 GCC can reload e from the wrong stack slot before
               popping the call arguments. Use the tagged result directly. */
            u16 hit = module_call(MOD_MUSIC, MUSIC_BUTTON, e);
            if (hit & MUSIC_HIT) key = (u8)hit;
        }
        if (key || e->button) net_notice = 0;
        if (key == '7' || key == '6' || key == KEY_UP || key == KEY_DOWN || key == KEY_ENTER ||
            key == KEY_LEFT || key == KEY_RIGHT ||
            ((e->button & 040) && e->row >= MUSIC_FIRST && e->row < MUSIC_FIRST+MUSIC_ROWS)) {
            MusicChoice choice = {.key = key, .row = (e->button & 040) ? e->row : 0};
            return pick(&choice);
        }
        if (key == '1') return command("music");
        if (key == '2') return command("stop");
        if (key == '3') return command("modem");
        if (key == '4') return command("время с эвм");
        if (key == '5' && connected) return command("отключись");
        return step();
    }
    case WIN_RELEASE:
        if (net_busy) module_call(MOD_ARGON_NET, NET_CANCEL, 0);
        net_busy = net_notice = 0;
        module_drop(MOD_ARGON_NET);
        module_drop(MOD_MUSIC_DIR);
        module_drop(MOD_MUSIC);
        if (found) {
            quiet();
            hangup();
            panel.argon = PANEL_FOUND;
        }
        return DN_OK;
    default: return DN_OK;
    }
}
