#include "abi.h"
#include "app_registry.h"
#include "banks.h"
#include "native.h"
#include "panel.h"
#include "calendar.h"
#include "tools_ui.h"
#include "v2_file.h"
#include "window.h"

typedef struct {
    u16 magic;
    u8 version, locale, layout, mono, sound, mouse;
} Settings;

static VolumeRequest volume;
static u32 device_sectors;
static u16 cf_status, device_status, fd_status[2], free_fd[2];
static u8 utility;
static char input[LINE_MAX + 1];
static const char *message;

static u16 config(VolumeRequest *item)
{
    u16 status = volume_call(V2_MOUNT, 0);
    if (!status)
        status = v2_named(0, "SYSTEM", V2_FIND, item);
    if (!status)
        status = v2_named(item->id, "CONFIG", V2_FIND, item);
    return status;
}

static u16 load(void)
{
    VolumeRequest item;
    u16 status = config(&item);
    if (!status)
        status = v2_named(item.id, "SETUP.CFG", V2_FIND, &item);
    Settings settings;
    if (!status)
        status = v2_small(&item, &settings, sizeof(settings));
    if (status)
        return status;
    if (item.bytes != sizeof(settings) || settings.magic != 0x534e || (settings.version != 1 && settings.version != 2) ||
        settings.mouse > settings.version ||
        (settings.locale | settings.layout | settings.mono | settings.sound) > 1)
        return DN_FORMAT;
    system_locale = settings.locale;
    language = settings.layout;
    screen_mono = settings.mono;
    system_sound = settings.sound;
    system_mouse = settings.mouse;
    console_palette();
    return DN_OK;
}

static u16 save(void)
{
    VolumeRequest item;
    u16 status = config(&item);
    Settings settings = {0x534e, 2, system_locale, language, screen_mono, system_sound, system_mouse};
    return status ? status : v2_store(item.id, "SETUP.CFG", &settings, sizeof(settings), V2_REPLACE);
}

static void append(char *line, u32 value)
{
    char digits[10];
    u8 n = 0;
    do {
        digits[n++] = '0' + value % 10;
        value /= 10;
    } while (value);
    line += text_length(line);
    while (n)
        *line++ = digits[--n];
    *line = 0;
}

static void quantity(u8 row, const char *name, u32 value)
{
    char line[WINDOW_INSIDE + 1];
    memset(line, ' ', 35);
    memcpy(line, name, text_length(name));
    line[35] = 0;
    append(line, value);
    window_row(row, line, UI_REPLY, -1);
}

static void show_clock(void)
{
    char now[] = "Время 00:00:00   Дата ----.--.--";
    u32 time = rtc_now;
    two(now + 6, time >> 16);
    two(now + 9, time >> 8);
    two(now + 12, time);
    if (clock_date != 0xffff) {
        now[22] = '2';
        now[23] = '0';
        date_text(now + 22);
    }
    char display[sizeof(now) + 1];
    display[0] = ' ';
    text_copy(display + 1, now, sizeof(now));
    window_row(3, display, UI_QUESTION, -1);
    window_row(4, clock_manual == CLOCK_NETWORK ? " Время из сети до перезагрузки." : clock_manual ? " Ручные часы по ВИ53. Время сбрасывается при загрузке." :
                  clock_elapsed ? " ВИ53. Показан отсчёт от запуска." : " Время получено от RTC.",
               UI_REPLY, -1);
}

static u8 number2(const char *s)
{
    if (s[0] < '0' || s[0] > '9' || s[1] < '0' || s[1] > '9')
        return 255;
    return (s[0] - '0') * 10 + s[1] - '0';
}

static u16 set_date(const char *s)
{
    if (text_length(s) != 10 || s[0] != '2' || s[1] != '0' || s[4] != '-' || s[7] != '-')
        return DN_INVALID;
    u8 year = number2(s + 2), month = number2(s + 5), day = number2(s + 8);
    if (year > 99 || !month || month > 12 || !day || day > month_length(month, year))
        return DN_INVALID;
    u16 serial = day - 1;
    for (u8 y = 0; y < year; ++y)
        serial += 365 + !(y & 3);
    for (u8 m = 1; m < month; ++m)
        serial += month_length(m, year);
    clock_date = serial;
    if (clock_manual) clock_manual = 1;
    return DN_OK;
}

static u16 set_time(const char *s)
{
    if (text_length(s) != 8 || s[2] != ':' || s[5] != ':')
        return DN_INVALID;
    u8 h = number2(s), m = number2(s + 3), sec = number2(s + 6);
    if (h >= 24 || m >= 60 || sec >= 60)
        return DN_INVALID;
    clock_hour = h;
    clock_minute = m;
    clock_second = sec;
    clock_manual = 1;
    rtc_now = ((u32)h << 16) | ((u16)m << 8) | sec;
    return DN_OK;
}

static u16 adjust(const char *line)
{
    static const struct {
        const char *ru, *en;
        u8 *value;
        u8 state;
    } choices[] = {
        {"язык русский", "language russian", &system_locale, 0},
        {"язык английский", "language english", &system_locale, 1},
        {"раскладка рус", "layout rus", &language, 1},
        {"раскладка лат", "layout lat", &language, 0},
        {"экран цвет", "screen color", &screen_mono, 0},
        {"экран моно", "screen mono", &screen_mono, 1},
        {"звук вкл", "sound on", &system_sound, 1}, {"звук выкл", "sound off", &system_sound, 0},
        {"мышь 1", "mouse 1", &system_mouse, 1}, {"мышь 2", "mouse 2", &system_mouse, 2},
        {"мышь вкл", "mouse on", &system_mouse, 2}, {"мышь выкл", "mouse off", &system_mouse, 0},
    };
    for (u8 i = 0; i < sizeof(choices) / sizeof(choices[0]); ++i) {
        if (tool_word(line, choices[i].ru) || tool_word(line, choices[i].en)) {
            *choices[i].value = choices[i].state;
            if (choices[i].value == &screen_mono)
                console_palette();
            return DN_BUSY;
        }
    }
    const char *arg = tool_arg(line, "дата");
    if (!arg)
        arg = tool_arg(line, "date");
    if (arg) {
        u16 status = set_date(arg);
        if (!status && !clock_manual) {
            u32 now = rtc_now;
            clock_hour = (u8)(now >> 16) % 24;
            clock_minute = now >> 8;
            clock_second = now;
            clock_manual = 1;
        }
        return status ? status : DN_BUSY;
    }
    arg = tool_arg(line, "время");
    if (!arg)
        arg = tool_arg(line, "time");
    if (arg) {
        if (tool_word(arg, "авто") || tool_word(arg, "auto")) {
            clock_manual = 0;
            clock_date = 0xffff;
            clock_hour = clock_minute = clock_second = 0;
            return DN_BUSY;
        }
        u16 status = set_time(arg);
        return status ? status : DN_BUSY;
    }
    if (tool_word(line, "сохрани настройки") || tool_word(line, "save settings")) {
        u16 status = save();
        if (!status)
            message = "Настройки сохранены.";
        return status ? status : DN_BUSY;
    }
    return DN_UNHANDLED;
}

static void resources(void)
{
    u16 lo, hi;
    VolumeRequest snapshot;
    device_status = disk_identify(&lo, &hi, 0);
    if (!device_status)
        device_sectors = ((u32)hi << 16) | lo;
    cf_status = volume_call(V2_MOUNT, 0);
    if (!cf_status)
        cf_status = volume_call(V2_INFO, &snapshot);
    if (!cf_status)
        volume = snapshot;
    for (u8 i = 0; i < 2; ++i) {
        u8 device = FD0_VOLUME + i;
        fd_status[i] = volume_on(device, V2_MOUNT, &snapshot);
        if (!fd_status[i])
            fd_status[i] = volume_on(device, V2_INFO, &snapshot);
        if (!fd_status[i])
            free_fd[i] = snapshot.offset;
    }
}

static void storage_rows(u8 row)
{
    if (device_status)
        window_row(row, " Сведения о диске недоступны.", UI_QUESTION, -1);
    else
        quantity(row, " IDE/CF, физические секторы", device_sectors);
    if (cf_status) {
        window_row(row + 1, " Системный диск недоступен.", UI_QUESTION, -1);
        window_row(row + 2, "", UI_REPLY, -1);
    } else {
        quantity(row + 1, " CF v2, секторов всего", volume.bytes);
        quantity(row + 2, " CF v2, секторов свободно", volume.offset);
    }
    for (u8 i = 0; i < 2; ++i) {
        if (fd_status[i])
            window_row(row + 3 + i, i ? " Диск 1 недоступен." : " Диск 0 недоступен.", UI_REPLY, -1);
        else
            quantity(row + 3 + i, i ? " Диск 1, свободно секторов   " :
                                      " Диск 0, свободно секторов   ", free_fd[i]);
    }
}

static void draw(void)
{
    if (utility == UTIL_SETTINGS) {
        show_clock();
        window_row(7, system_locale ? " Язык каталога          |   Английский" : " Язык каталога          |   Русский", UI_REPLY, -1);
        window_row(8, language ? " Раскладка              |   РУС" : " Раскладка              |   ЛАТ", UI_REPLY, -1);
        window_row(9, screen_mono ? " Экран                  |   Монохромный" : " Экран                  |   Цветной", UI_REPLY, -1);
        window_row(10,system_sound ? " Показ и будильник      |   Звук включён" :
                                     " Показ и будильник      |   Звук выключен", UI_REPLY, -1);
        window_row(11,system_mouse == 2 ? " Указатель              |   Скорость мыши  2x" :
                      system_mouse ? " Указатель              |   Скорость мыши  1x" :
                                     " Указатель              |   Мышь выключена", UI_REPLY, -1);
    } else if (utility == UTIL_MONITOR) {
        quantity(4, " ОЗУ, КиБ", ram_banks * 8);
        quantity(5, " Свободно в пуле банков, КиБ", bank_available() * 8);
        quantity(6, " Активные программы DNEX", native_tasks);
        quantity(7, " Активные сценарии DNAP", app_active());
        storage_rows(10);
    }
    window_row(WINDOW_ACTIONS, input, UI_COMMAND, *input ? (i16)text_length(input) : -1);
    window_row(WINDOW_MESSAGE, message ? message : "", UI_QUESTION, -1);
}

static u16 command(const char *line)
{
    message = 0;
    if (utility == UTIL_SETTINGS)
        return adjust(line);
    if (tool_word(line, "обнови") || tool_word(line, "refresh")) {
        resources();
        return DN_BUSY;
    }
    return DN_UNHANDLED;
}

static u16 event(u8 key)
{
    if (key == KEY_ESCAPE)
        return DN_DONE;
    if (key == KEY_ENTER) {
        if (!*input)
            return DN_OK;
        u16 status = command(input);
        if (utility == UTIL_INSTALL) {
            char line[LINE_MAX + 1];
            text_copy(line, input, sizeof(line));
            status = module_call(MOD_REGISTRY, REG_COMMAND, line);
            if (!status)
                message = "Команда выполнена.";
        }
        input[0] = 0;
        return status == DN_UNHANDLED ? DN_INVALID : status ? status : DN_BUSY;
    }
    if (key) {
        u16 n = text_length(input);
        if (key == KEY_BACKSPACE && n)
            input[n - 1] = 0;
        if (key >= ' ' && n < LINE_MAX) {
            input[n] = key;
            input[n + 1] = 0;
        }
        return DN_BUSY;
    }
    return DN_OK;
}

u16 module_main(u16 op, void *arg)
{
    switch (op) {
    case UTIL_LOAD: return load();
    case WIN_OPEN:
        utility = (u16)arg;
        if (!utility || utility==UTIL_DISK || utility > UTIL_INSTALL)
            return DN_INVALID;
        input[0] = 0;
        message = 0;
        if (utility == UTIL_MONITOR)
            resources();
        return DN_OK;
    case WIN_DRAW: draw(); return DN_OK;
    case WIN_EVENT: return event(((const WindowEvent *)arg)->key);
    case WIN_APP_LINE: {
        const char *line = ((const WindowLine *)arg)->line;
        if (utility == UTIL_INSTALL) {
            u16 status = module_call(MOD_REGISTRY, REG_COMMAND, (void *)line);
            if (!status)
                message = "Команда выполнена. Итог доступен в диалоге.";
            return status ? status : DN_BUSY;
        }
        return command(line);
    }
    case WIN_RELEASE:
        return DN_OK;
    default: return DN_OK;
    }
}
