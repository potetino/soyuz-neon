#include "keyboard.h"

enum KeyboardCommand {
    SENSOR_MODE = 014,
    SCAN_CLOCK = 050,
    READ_ROWS = 0120,
    END_INTERRUPT = 0340
};

typedef struct {
    u16 scan;
    u8 lat, shifted, rus;
} KeyMap;

/* Physical matrix positions from neonkeys.cpp and P16KBE.MAC. */
static const KeyMap map[] = {
    {0x303, 'a', 'A', 'а'}, {0x320, 'b', 'B', 'б'}, {0x202, 'c', 'C', 'ц'},
    {0x206, 'd', 'D', 'д'}, {0x108, 'e', 'E', 'е'}, {0x201, 'f', 'F', 'ф'},
    {0x205, 'g', 'G', 'г'}, {0x620, 'h', 'H', 'х'}, {0x308, 'i', 'I', 'и'},
    {0x101, 'j', 'J', 'й'}, {0x203, 'k', 'K', 'к'}, {0x220, 'l', 'L', 'л'},
    {0x403, 'm', 'M', 'м'}, {0x210, 'n', 'N', 'н'}, {0x305, 'o', 'O', 'о'},
    {0x208, 'p', 'P', 'п'}, {0x301, 'q', 'Q', 'я'}, {0x310, 'r', 'R', 'р'},
    {0x404, 's', 'S', 'с'}, {0x410, 't', 'T', 'т'}, {0x204, 'u', 'U', 'у'},
    {0x506, 'v', 'V', 'ж'}, {0x304, 'w', 'W', 'в'}, {0x405, 'x', 'X', 'ь'},
    {0x302, 'y', 'Y', 'ы'}, {0x606, 'z', 'Z', 'з'}, {0x402, '^', '~', 'ч'},
    {0x120, '[', '{', 'ш'}, {0x106, ']', '}', 'щ'}, {0x605, '_', '_', 'ъ'},
    {0x520, '\\', '|', 'э'}, {0x306, '@', '`', 'ю'},
    {0x102, '1', '!', 0}, {0x104, '2', '"', 0}, {0x103, '3', '#', 0},
    {0x008, '4', '$', 0}, {0x110, '5', '%', 0}, {0x105, '6', '&', 0},
    {0x020, '7', '\'', 0}, {0x006, '8', '(', 0}, {0x706, '9', ')', 0},
    {0x720, '0', '0', 0}, {0x408, ' ', ' ', 0}, {0x406, ',', '<', 0},
    {0x505, '.', '>', 0}, {0x708, ':', '*', 0}, {0x001, ';', '+', 0},
    {0x705, '-', '=', 0}, {0x710, '/', '?', 0},
    {0x608, KEY_ENTER, KEY_ENTER, 0}, {0x780, KEY_ENTER, KEY_ENTER, 0}, {0x180, KEY_TAB, KEY_TAB, 0},
    {0x503, KEY_BACKSPACE, KEY_DELETE, 0}, {0x420, KEY_LEFT, KEY_HOME, 0},
    {0x508, KEY_RIGHT, KEY_END, 0}, {0x610, KEY_UP, KEY_UP, 0},
    {0x510, KEY_DOWN, KEY_DOWN, 0}, {0x080, KEY_ESCAPE, KEY_ESCAPE, 0}
};

u8 language = 1;
static u8 caps;
static u8 previous[8];
KeyQueue keyboard_queue;
static u8 enabled, poll_count;

static u8 new_key(const u8 *state, u16 scan)
{
    u8 row = scan >> 8;
    u8 code = scan & 7;
    if (code)
        return (state[row] & 7) == code && (previous[row] & 7) != code;
    return (state[row] & ~previous[row] & (u8)scan) != 0;
}

void keyboard_sample(void)
{
    if (++poll_count == 4) {
        poll_count = 0;
        clock_sample();
    }
    if (!enabled)
        return;
    u8 state[8];
    u8 changed = 0;
    MMIO16(KBD_COMMAND) = READ_ROWS;
    for (u8 i = 0; i < 8; ++i) {
        state[i] = MMIO16(KBD_DATA);
        changed |= state[i] ^ previous[i];
    }
    u8 unstable = 0;
    if (changed) {
        MMIO16(KBD_COMMAND) = READ_ROWS;
        for (u8 i = 0; i < 8; ++i)
            unstable |= state[i] ^ (u8)MMIO16(KBD_DATA);
    }
    /* With auto-increment, End Interrupt releases Sensor RAM for the next scan. */
    MMIO16(KBD_COMMAND) = END_INTERRUPT;
    if (!changed || unstable)
        return;
    u8 shift = (state[4] & 0x40) != 0;
    u8 ctrl = state[2] & 0x80;
    u8 key = KEY_NONE;
    if (new_key(state, 0x480)) {
        if (shift)
            language ^= 1;
        else
            caps ^= 1;
    }
    if (ctrl && new_key(state, 0x080)) {
        keyboard_queue.take = keyboard_queue.put;
        keyboard_queue.dropped = 0;
        key = KEY_WINDOW_ABORT;
    } else if (ctrl && new_key(state, 0x180))
        key = KEY_TASKS;
    else if (ctrl && new_key(state, 0x201))
        key = KEY_CONSOLE;
    else if (ctrl && new_key(state, 0x608))
        key = KEY_APP_LANGUAGE;
    else if (ctrl && new_key(state, 0x620))
        key = KEY_HELP;
    else if (ctrl && new_key(state, 0x404))
        key = shift ? KEY_APP_SAVE_AS : KEY_APP_SAVE;
    else if (ctrl && new_key(state, 0x305))
        key = KEY_APP_OPEN;
    else if (ctrl && new_key(state, 0x210))
        key = KEY_APP_NEW;
    else if (ctrl && new_key(state, 0x610))
        key = shift ? KEY_OPS_UP : KEY_TALK_UP;
    else if (ctrl && new_key(state, 0x510))
        key = shift ? KEY_OPS_DOWN : KEY_TALK_DOWN;
    else if (ctrl && language && new_key(state, 0x108))
        key = shift ? (u8)'Ё' : (u8)'ё';
    else {
        for (u8 i = 0; i < sizeof(map) / sizeof(map[0]); ++i) {
            const KeyMap *entry = &map[i];
            if (!new_key(state, entry->scan))
                continue;
            if (language && entry->rus) {
                key = entry->rus;
                if (shift != caps)
                    key -= key < 0xe0 ? 0x20 : 0x50;
            } else {
                u8 is_letter = entry->lat >= 'a' && entry->lat <= 'z';
                key = (shift ^ (caps && is_letter)) ? entry->shifted : entry->lat;
            }
            break;
        }
    }
    for (u8 i = 0; i < 8; ++i)
        previous[i] = state[i];
    if (key)
        keyboard_enqueue(key);
}

void keyboard_enable(void)
{
    if (enabled)
        return;
    MMIO16(KBD_COMMAND) = SENSOR_MODE;
    MMIO16(KBD_COMMAND) = SCAN_CLOCK;
    MMIO16(KBD_COMMAND) = END_INTERRUPT;
    enabled = 1;
}

u8 keyboard_poll(void)
{
    keyboard_sample();
    return keyboard_dequeue();
}

