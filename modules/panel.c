#include "display.h"
#include "expansion.h"
#include "knowledge.h"
#include "native.h"
#include "panel.h"
#include "alarm.h"
#include "system_tools.h"
#include "window.h"
#include "panel_art.h"
#include "volume2.h"

#define PANEL_ROWS 22
#define PANEL_STRIDE 104
#define PANEL_TOP 3
#define PANEL_OFFSET 013000
#define VM2_COLORS (64 + 2 * 16 + 12)
#define VM2_FLAGS ((5u << 10) | (9u << 6) | (2u << 4))
#define PULSE_TICKS 5
#define RAM_COLUMN 24
#define CPU_COLUMN 10
#define RAM_BYTES 10

_Static_assert(GRAPHICS_TAO + 4 * RASTER_ROWS <= PANEL_OFFSET, "Keep the graphics descriptors");
_Static_assert(PANEL_OFFSET + PANEL_ROWS * PANEL_STRIDE <= BANK_BYTES, "Panel raster fits");
_Static_assert(PANEL_ROWS < 40, "Preserve the journal header");

typedef struct {
    u16 until;
    u8 state;
} Pulse;

static Pulse fd, query;
static u8 shown[ICON_COUNT];
static u16 shown_ram;

/* The source lives in the module or on the stack while UR2 maps video RAM. */
static void blit(u16 offset, const u8 *source, u16 width, u16 rows)
{
    u16 saved = MMIO16(UR2);
    volatile u8 *screen = (volatile u8 *)(BOOT_WINDOW + offset);
    MMIO16(UR2) = video_bank + 2 * WINDOW_STEP;
    while (rows--) {
        for (u16 x = 0; x < width; ++x)
            screen[x] = *source++;
        screen += PANEL_STRIDE;
    }
    MMIO16(UR2) = saved;
}

static void prepare(void)
{
    const u16 palette[] = {0, raster_color(136, 136, 136), 0xffff, 0};
    u8 high[4], low[4];
    for (u16 i = 0; i < 4; ++i) {
        high[i] = palette[i] >> 8;
        low[i] = palette[i];
    }
    graphics_write(2, VM2_COLORS, high, sizeof(high));
    graphics_write(2, VM2_COLORS + 256, low, sizeof(low));

    u16 saved = MMIO16(UR2);
    volatile u16 *raster = (volatile u16 *)(BOOT_WINDOW + PANEL_OFFSET);
    MMIO16(UR2) = video_bank + 2 * WINDOW_STEP;
    for (u16 i = 0; i < PANEL_ROWS * PANEL_STRIDE / 2; ++i)
        *raster++ = 0;
    MMIO16(UR2) = saved;

    u16 lines[PANEL_ROWS][2];
    u32 address = ((u32)video_bank << 6) + (2 * BANK_BYTES + PANEL_OFFSET) / 4;
    for (u16 y = 0; y < PANEL_ROWS; ++y) {
        lines[y][0] = address;
        lines[y][1] = (u16)(address >> 16) | VM2_FLAGS;
        address += PANEL_STRIDE / 4;
    }
    graphics_write(2, CONSOLE_TAO, lines, sizeof(lines));
    memset(shown, 255, sizeof(shown));
}

static void label(u16 banks, u8 cpu)
{
    extern const u8 dn_font[][8], dn_glyph[256];
    u8 pixels[8][RAM_BYTES] = {{0}};
    char text[9];
    u8 count = 0;
    if (cpu) {
        text_copy(text, "8 МГц", sizeof(text));
        count = 5;
    } else if (banks) {
        u8 mib = !(banks & 127);
        u16 units = mib ? banks >> 7 : banks << 3;
        char digits[5];
        u8 n = 0;
        do {
            u16 next = units / 10;
            digits[n++] = '0' + units - next * 10;
            units = next;
        } while (units);
        while (n)
            text[count++] = digits[--n];
        text[count++] = ' ';
        text[count++] = mib ? 'М' : 'К';
        if (!mib && count <= 5) text[count++] = 'и';
        text[count++] = 'Б';
    } else {
        text[count++] = '-';
    }
    u16 start = 2;
    for (u8 i = 0; i < count; ++i) {
        if (text[i] == ' ') {
            start += 3;
            continue;
        }
        const u8 *glyph = dn_font[dn_glyph[(u8)text[i]]];
        for (u8 y = 0; y < 8; ++y)
            for (u8 x = 0; x < 5; ++x)
                if (glyph[y] & (1 << x)) {
                    u16 dot = start + x;
                    pixels[y][dot >> 2] |= (banks ? 2 : 1) << (2 * (dot & 3));
                }
        start += 6;
    }
    if (cpu) {
        for (u8 y = 0; y < 8; ++y)
            blit(PANEL_OFFSET + (7+y) * PANEL_STRIDE + CPU_COLUMN, pixels[y], 8, 1);
    } else
        blit(PANEL_OFFSET + 7 * PANEL_STRIDE + RAM_COLUMN, pixels[0], RAM_BYTES, 8);
}

static u8 hold(Pulse *pulse, u16 tick, u8 state)
{
    if (state) {
        pulse->state = state;
        pulse->until = tick + PULSE_TICKS;
    } else if ((i16)(tick - pulse->until) >= 0) {
        pulse->state = 0;
    }
    return pulse->state;
}

static void update(u16 tick)
{
    u8 rebuild = panel.rebuild;
    if (rebuild) {
        prepare();
        label(1, 1);
        fd.state = query.state = 0;
        panel.rebuild = 0;
    }
    u8 events = panel.events;
    panel.events = 0;
    u8 fd_status = panel.fd[0] > panel.fd[1] ? panel.fd[0] : panel.fd[1];
    u8 fd_active = hold(&fd, tick, events & PANEL_FD_READ ? ART_FDD_READ : 0);
    u8 busy = hold(&query, tick, events & PANEL_REQUEST);
    u8 manual = window_active == WIN_MANUAL || (!window_active && native_capture == NATIVE_MANUAL);
    const u8 next[ICON_COUNT] = {
        [ICON_RAM] = ram_banks ? ART_RAM_KNOWN : ART_RAM_UNKNOWN,
        [ICON_CPU] = ART_CPU_ACTIVE,
        [ICON_KEYBOARD] = manual ? ART_KEYBOARD_MANUAL : ART_KEYBOARD_DIALOG,
        [ICON_MOUSE] = !panel.mouse ? ART_MOUSE_ABSENT : window_active == WIN_MANUAL && system_mouse ?
                       ART_MOUSE_MANUAL : ART_MOUSE_INACTIVE,
        [ICON_A2] = panel.a2,
        [ICON_ARGON] = panel.argon,
        [ICON_CF] = ART_CF_READY,
        [ICON_FDD] = fd_status == PANEL_READY && fd_active ? fd_active : fd_status,
        [ICON_NETWORK] = panel.network ? ART_NETWORK_CONNECTED : ART_NETWORK_DOWN,
        [ICON_SOUND] = panel.playing ? ART_SOUND_PLAYING : system_sound ? ART_SOUND_READY : ART_SOUND_MUTED,
        [ICON_ALARM] = alarm_state.personal || alarm_state.armed || alarm_state.ringing ? ART_ALARM_ON : ART_ALARM_OFF,
        [ICON_AI] = !panel.language_ready || safe_mode ? ART_AI_ABSENT :
                    busy || panel.checking || fs_copying() || (know_running() && !know_waiting()) ?
                    ART_AI_BUSY : ART_AI_READY,
    };
    for (u16 i = 0; i < ICON_COUNT; ++i) {
        if (next[i] != shown[i]) {
            blit(PANEL_OFFSET + PANEL_TOP * PANEL_STRIDE + columns[i],
                 rasters[offsets[i] + next[i]], 5, 16);
            shown[i] = next[i];
        }
    }
    if (rebuild || ram_banks != shown_ram) {
        label(ram_banks, 0);
        shown_ram = ram_banks;
    }
}

static void devices(void)
{
    u16 apple = a2_card_base();
    u8 argon = argon_detected();
    ui_text("Процессор Н1806ВМ2, 8 МГц. Оперативная память ");
    ui_number(ram_banks << 3);
    ui_line(" КиБ.");
    ui_line("Ядро управляет экраном и принимает ввод с клавиатуры.");
    ui_line(!system_mouse ? "Мышь отключена в настройках." :
            panel.mouse ? "Мышь обнаружена. Доступна в ручном режиме." :
                          "Мышь пока не подавала сигнал.");
    ui_line(clock_manual == CLOCK_NETWORK ? "Время получено из сети." : clock_manual ? "Время задано вручную." : clock_elapsed ? "Время отсчитывает система." : "Время поступает от аппаратных часов.");
    ui_line(system_sound ? "Системный звук включён." : "Системный звук выключен.");
    u16 ide = fs_mount(PRIMARY);
    ui_line(ide ? "Системный диск (IDE/CF) недоступен." : volume_end(PRIMARY, V2_ACCESS) ?
            "Системный диск (IDE/CF) доступен для чтения." :
            "Системный диск (IDE/CF) доступен для чтения и записи.");
    for (u8 device = FD0_VOLUME; device <= FD1_VOLUME; ++device) {
        u16 status = fs_mount(device);
        ui_text(device == FD0_VOLUME ? "Диск 0 (Дискета 0, FD0) " : "Диск 1 (Дискета 1, FD1) ");
        ui_line(!status ? (volume_end(device, V2_ACCESS) ? "доступен для чтения." : "доступен. Запись DNFS v2.") :
                status == DN_NO_MEDIA ? "нет дискеты." :
                status == DN_TIMEOUT ? "нет ответа." : "ошибка чтения.");
    }
    ui_line(!apple ? "Плата A2PICO не обнаружена." :
            MMIO16(apple + 26) < 0x0101 ? "A2PICO обнаружена. Нужна новая прошивка." :
            panel.a2 == PANEL_READY ? "A2PICO работает. Запущен Apple IIe." :
            "A2PICO обнаружена. Доступны Apple IIe и дискеты.");
    if (apple && MMIO16(apple + 26) >= 0x0101)
        ui_line("  Для запуска введите «Открой A2PICO».");
    if (!argon) ui_line("Плата АРГОН не обнаружена.");
    else if (ARGON_PORT(9) < 3 || (ARGON_PORT(10) & 3) != 3)
        ui_line("АРГОН обнаружен. Драйвер несовместим с прошивкой.");
    else {
        ui_line(ARGON_PORT(10) & 010 ? "АРГОН обнаружен. Доступны сеть и музыка PSG, MID, MOD." :
                                       "АРГОН обнаружен. Доступны сеть и музыка PSG.");
        ui_line(panel.network ? "Соединение TCP открыто." : "Открытых соединений TCP нет.");
        ui_line("  Для управления введите «Открой Аргон».");
        if (panel.playing) ui_line("Играет музыка.");
    }
}

u16 module_main(u16 op, void *arg)
{
    if (op == PANEL_DEVICES) { devices(); return DN_OK; }
    if (op == PANEL_START) {
        panel.a2 = a2_card_base() ? PANEL_FOUND : PANEL_ABSENT;
        panel.argon = argon_detected() ? PANEL_FOUND : PANEL_ABSENT;
        panel.events = 0;
    }
    update((u16)arg);
    return DN_OK;
}
