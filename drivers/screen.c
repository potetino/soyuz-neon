#include "core.h"
#include "banks.h"
#include "display.h"
#include "dialogue.h"
#include "status.h"
#include "window.h"
#include "native.h"
#include "system_tools.h"
#include "panel.h"

#define SCAN_STRIDE   RASTER_STRIDE
#define SCAN_LINES    RASTER_ROWS
#define PAGE_LINES    RASTER_PAGE_ROWS
#define TABLE_BANK    (video_bank + 2 * WINDOW_STEP)
#define TAO_OFFSET    CONSOLE_TAO
#define OPS_COLS      31
#define ROLE_SHIFT    2
#define TEXT_TOP      UI_TEXT_TOP
#define ROW_SCANS     UI_ROW_SCANS
#define HISTORY_LINES 128
#define HISTORY_MASK  (HISTORY_LINES - 1)
#define SCROLL_STEP   8
#define HISTORY_BYTES ((TEXT_COLS + 1) * HISTORY_LINES)

typedef struct {
    u16 bank;
    u8 width, head, count, back, col, dirty;
} Pane;

_Static_assert(UI_TEXT_LEFT + 6 * TEXT_COLS <= SCAN_STRIDE * 8, "Screen margins");
_Static_assert(HISTORY_BYTES <= BANK_BYTES, "Pane histories fit in LOG_BANK");

extern const u8 dn_font[][8], dn_glyph[256];
/* Logical cells and the physical row cache share the journal's unused half. */
#define CELLS ((char (*)[TEXT_COLS])(APERTURE + 4096))
u8 ui_continued[TEXT_ROWS];
static Pane talk = { .bank = ARENA_LOG, .width = TEXT_COLS };
static Pane operations = { .bank = ARENA_JOURNAL, .width = OPS_COLS };
static u8 header_dirty, journal, role, drawn_rows, drawn_top;
static u8 pending, front, first, overlay, console_ready;
static u8 changed[TEXT_ROWS], strip_side[2];
static i8 carets[TEXT_ROWS];

/* The journal leaves 4 KiB in its bank. Cache each displayed glyph run
   by physical slot, independent of where scrolling puts it on the screen. */
typedef struct {
    char text[TEXT_COLS];
    i16 caret;
} Run;
#define CACHE_BANK (arena_bank + ARENA_JOURNAL)
#define RUNS ((Run *)(CELLS + TEXT_ROWS))
#define SHADOW 512
#define HEADER 40
#define STRIP_TOP (TEXT_TOP + ROW_SCANS * TEXT_ROWS)
#define TABLE2 (video_bank + 4 * WINDOW_STEP)
_Static_assert((OPS_COLS + 1) * HISTORY_LINES <= 4096, "Journal half bank");
_Static_assert(TEXT_ROWS * (sizeof(Run) + TEXT_COLS) <= 4096, "Row cache");
_Static_assert(STRIP_TOP + 2 * ROW_SCANS - HEADER <= PAGE_LINES + 4096 / SCAN_STRIDE,
               "Hidden rows fit before the tables");
_Static_assert(STRIP_TOP - HEADER >= PAGE_LINES && 266 >= PAGE_LINES &&
               ROW_SCANS == 8, "Each footer band uses eight contiguous scans");
static u16 slots[TEXT_ROWS], header;
static u16 descriptors[2][TEXT_ROWS + 1];
static u16 pointer_x, pointer_y;
static u8 pointer_visible;
u8 graphics_active;
u8 screen_mono;

static u16 video_offset(u16 y)
{
    if (y < PAGE_LINES)
        return y * SCAN_STRIDE;
    return 8192 + (y - PAGE_LINES) * SCAN_STRIDE;
}

/* Use the existing text raster and one matching shadow slot per row.
   SHADOW is an internal tag, removed before calculating physical offsets. */
static u16 raster_offset(u16 y)
{
    return y < SHADOW ? video_offset(y) :
           3 * BANK_BYTES + video_offset(y - SHADOW - HEADER);
}

static volatile u8 *scanline(u16 y)
{
    u16 offset = raster_offset(y);
    bank_select(video_bank + ((offset >> 13) * WINDOW_STEP));
    return (volatile u8 *)(APERTURE + (offset & 017777));
}

static u8 slot(u8 row)
{
    row += first;
    return row < TEXT_ROWS ? row : row - TEXT_ROWS;
}

/* Two seven-scan cursor buffers in the unused gap between palette and
   primary TAO. Each field table owns one, so the displayed mark and the
   clean text cache both stay intact until the new field is published. */
#define POINTER_OFFSET 1024
#define POINTER_SCANS 7
_Static_assert(POINTER_OFFSET + 2 * POINTER_SCANS * SCAN_STRIDE <= TAO_OFFSET,
               "Pointer overlays must fit before the console descriptors");

static u32 cursor_line(u16 src, u16 dy)
{
    u8 pixels[SCAN_STRIDE];
    u16 prev = MMIO16(UR6);
    memcpy(pixels, (const void *)scanline(src), SCAN_STRIDE);
    u16 half = dy == 3 ? 3 : 0;
    for (u16 x = pointer_x - half; x <= pointer_x + half; ++x)
        pixels[x >> 3] ^= 1 << (x & 7);
    u16 offset = POINTER_OFFSET + (dy + front * POINTER_SCANS) * SCAN_STRIDE;
    bank_select(TABLE_BANK);
    memcpy((void *)(APERTURE + offset), pixels, SCAN_STRIDE);
    bank_restore(prev);
    return ((u32)TABLE_BANK << 6) + offset / 4;
}

void ui_pointer(u16 x, u16 y, u8 visible)
{
    if (visible == pointer_visible && (!visible || (pointer_x == x && pointer_y == y)))
        return;
    pointer_x = x;
    pointer_y = y;
    pointer_visible = visible;
    pending = 1;
}

/* Resolve the font once per character. Column zero ends on a byte
   boundary, then each group of four six-bit glyphs occupies three bytes. */
_Static_assert(UI_TEXT_LEFT % 8 == 2 && TEXT_COLS == 62, "Packed text scan");
extern void text_scan(volatile u8 *dst, const u8 **glyphs);

static void band(u16 y, const char *line, u8 width, i16 caret)
{
    static const u8 underline = 037;
    const u8 *glyphs[TEXT_COLS];
    for (u8 i = 0; i < TEXT_COLS; ++i)
        glyphs[i] = i < width ? dn_font[dn_glyph[(u8)line[i]]] : dn_font[0];
    for (u8 gy = 0; gy < ROW_SCANS; ++gy) {
        keyboard_sample();
        if (gy == 7 && caret >= 0 && caret < TEXT_COLS)
            glyphs[caret] = &underline;
        text_scan(scanline(y + gy) + UI_TEXT_LEFT / 8, glyphs);
    }
}

/* Stop in fixed code. Write straight to the current raster, bypassing
   window owners, history, module loading and all disk services. */
void stack_fault(void)
{
    static const char msg[] = "ОШИБКА СТЕКА. Работа остановлена. Запись закрыта.";
    safe_mode = 1;
    if (console_ready) {
        band(slots[slot(11)], msg, sizeof(msg) - 1, -1);
        graphics_table(CONSOLE_TAS);
    }
    for (;;) { }
}

static void rule(u16 y)
{
    memset((void *)scanline(y) + UI_TEXT_LEFT / 8, 0377, 47);
}

static void headers(void)
{
    char label[TEXT_COLS];
    memset(label, ' ', sizeof(label));
    if (journal)
        memcpy(label, "ЖУРНАЛ", 6);
    if (journal ? operations.back : talk.back)
        label[TEXT_COLS - 2] = '^';
    band(header, label, TEXT_COLS, -1);
}

static void palette(u16 index, u16 color)
{
    MMIO8(APERTURE + index) = color >> 8;
    MMIO8(APERTURE + 256 + index) = color;
}

void console_palette(void)
{
    u16 previous = bank_window(TABLE_BANK);
    palette(31, screen_mono ? raster_color(255, 255, 255) : raster_color(0x87, 0xe6, 0xcd));
    /* Separate 1-bit palette pairs for the switcher, shared by both fields. */
    palette(512, 0); palette(528, 0); palette(544, 0);
    palette(526, screen_mono ? raster_color(48,48,48) : raster_color(16,44,80));
    palette(527, raster_color(240,248,248));
    palette(542, screen_mono ? raster_color(232,232,232) : raster_color(104,224,240));
    palette(543, raster_color(0,12,24));
    palette(558, screen_mono ? raster_color(80,80,80) : raster_color(24,80,136));
    palette(559, raster_color(248,252,248));
    palette(47, screen_mono ? raster_color(190, 190, 190) : raster_color(0xff, 0xd1, 0x8d));
    bank_restore(previous);
}

static void video_address(u16 target, u32 address, u16 flags)
{
    MMIO16(target) = address;
    MMIO16(target + 2) = (u16)(address >> 16) | flags;
}

void graphics_write(u16 page, u16 offset, const void *bytes, u16 length)
{
    u16 previous = bank_window(video_bank + page * WINDOW_STEP);
    memcpy((void *)(APERTURE + offset), bytes, length);
    bank_restore(previous);
}

void graphics_table(u16 tas)
{
    u16 previous = bank_window(0);
    u32 table = (u32)TABLE_BANK << 6;
    video_address(APERTURE + 004, table, 0);
    if (tas == CONSOLE_TAS) {
        console_ready = 1;
        if (front)
            tas += FIELD_BYTES;
    }
    video_address(APERTURE + 010, table + tas / 4, 0);
    bank_restore(previous);
}

static void prepare_video(void)
{
    u16 previous = MMIO16(UR6);
    for (u16 scan = 0; scan <= SCAN_LINES; ++scan) {
        keyboard_sample();
        volatile u8 *pixels = scanline(scan);
        for (u8 x = 0; x < SCAN_STRIDE; ++x)
            pixels[x] = 0;
    }

    bank_select(TABLE_BANK);
    for (u16 i = 0; i < 512; ++i)
        MMIO8(APERTURE + i) = 0;
    palette(15, raster_color(0xed, 0xf3, 0xf9));
    palette(30, raster_color(0x14, 0x23, 0x37));
    console_palette();
    palette(62, raster_color(0x14, 0x23, 0x37));
    palette(63, raster_color(0xaf, 0xc5, 0xd5));

    u32 table = (u32)TABLE_BANK << 6;
    u32 raster = (u32)video_bank << 6;
    for (u16 y = 0; y <= SCAN_LINES; ++y) {
        u32 pixels = raster + video_offset(y) / 4;
        u16 pn = y >= 257 && y < 279 ? 1 : y >= 282 ? 3 : 0;
        u16 tao = APERTURE + TAO_OFFSET + 4 * y;
        video_address(tao, pixels, (5 << 10) | (pn << 4));
    }
    for (u16 y = HEADER; y < STRIP_TOP + 2 * ROW_SCANS; ++y) {
        if (!(y & 7)) keyboard_sample();
        memset((void *)scanline(SHADOW + y), 0, SCAN_STRIDE);
    }
    bank_select(TABLE2);
    u32 alternate = ((u32)TABLE2 << 6) + SECOND_TAO / 4;
    for (u16 i = 0; i < 313; ++i) {
        u16 y = i >= 2 && i < 302 ? i - 2 : SCAN_LINES;
        u16 entry = APERTURE + 4096 + 4 * i;
        u32 addr = table + TAO_OFFSET / 4 + y;
        video_address(entry, addr, 0);
        if ((y >= HEADER && y < HEADER + 8) ||
            (y >= TEXT_TOP && y < TEXT_TOP + TEXT_ROWS * ROW_SCANS))
            addr = alternate + y;
        video_address(entry + FIELD_BYTES, addr, 0);
    }
    for (u8 i = 0; i < TEXT_ROWS; ++i)
        slots[i] = TEXT_TOP + i * ROW_SCANS;
    header = HEADER;
    bank_select(CACHE_BANK);
    memset(RUNS, ' ', sizeof(Run) * TEXT_ROWS);
    for (u8 i = 0; i < TEXT_ROWS; ++i)
        RUNS[i].caret = -1;
    memset(carets, -1, sizeof(carets));
    front = 1;  /* The first publication selects the primary table. */
    rule(257);
    header_dirty = talk.dirty = operations.dirty = 1;
    panel.rebuild = 1;
    bank_restore(previous);
}

void video_init(void)
{
    prepare_video();
    ui_clear();
}

void graphics_restore(void)
{
    if (!graphics_active)
        return;
    graphics_active = 0;
    header_dirty = 1;
    pending = 1;
    drawn_rows = 0;
    talk.dirty = 1;
    editor_redraw();
    ui_status(dialog_status(), rtc_now);
}

static char *history_row(const Pane *pane, u8 index)
{
    bank_select(arena_bank + pane->bank);
    return (char *)(APERTURE + (u16)index * (pane->width + 1));
}

static u8 scroll_limit(const Pane *pane)
{
    return pane->count > TEXT_ROWS ? pane->count - TEXT_ROWS : 0;
}

static void new_line(Pane *pane, u8 continued)
{
    if (pane->count)
        pane->head = (pane->head + 1) & HISTORY_MASK;
    if (pane->count < HISTORY_LINES)
        ++pane->count;
    if (pane->back && pane->back < scroll_limit(pane))
        ++pane->back;
    if (!pane->back || pane->back == scroll_limit(pane))
        pane->dirty = 1;
    u16 previous = MMIO16(UR6);
    char *row = history_row(pane, pane->head);
    row[0] = continued;
    memset(row + 1, ' ', pane->width);
    bank_restore(previous);
    pane->col = 0;
}

void ui_clear(void)
{
    talk.count = talk.head = talk.back = talk.col = 0;
    drawn_rows = 0;
    talk.dirty = header_dirty = 1;
}

u8 ui_journal_open(void)
{
    return journal;
}

void ui_journal(u8 visible)
{
    if (journal == visible)
        return;
    if (pointer_visible)
        ui_pointer(pointer_x, pointer_y, 0);
    journal = visible;
    drawn_rows = 0;
    header_dirty = 1;
    (journal ? &operations : &talk)->dirty = 1;
}

void ui_scroll(u8 right, i8 direction)
{
    ui_journal(right);
    Pane *pane = right ? &operations : &talk;
    u8 old = pane->back;
    if (direction < 0) {
        u8 next = old + SCROLL_STEP;
        u8 limit = scroll_limit(pane);
        pane->back = next < limit ? next : limit;
    } else {
        pane->back = old > SCROLL_STEP ? old - SCROLL_STEP : 0;
    }
    if (old != pane->back)
        pane->dirty = header_dirty = 1;
}

/* A2PICO owns the interior only while it is streaming. A change of
   focus must not expose text descriptors underneath its scan lines. */
void ui_video_line(u16 y, const u16 *line)
{
    overlay = line != 0;
    if (line)
        graphics_write(front ? 4 : 2, (front ? SECOND_TAO : TAO_OFFSET) + y * 4, line, 4);
    else {
        memset(descriptors[front], 0, sizeof(descriptors[front]));
        pending = 1;
    }
}

extern u16 text_changed(const char *a, const char *b);
extern void text_copy_row(char *dst, const char *src);

static void prepare_row(u8 row, i16 caret)
{
    u8 pos = slot(row);
    bank_select(CACHE_BANK);
    Run *saved = RUNS + pos;
    char *text = CELLS[row];
    if (saved->caret == caret && !text_changed(saved->text, text))
        return;
    text_copy_row(saved->text, text);
    saved->caret = caret;
    slots[pos] ^= SHADOW;
    band(slots[pos], text, TEXT_COLS, caret);
}

static void render(Pane *pane)
{
    u8 shown = pane->count - pane->back;
    if (shown > TEXT_ROWS)
        shown = TEXT_ROWS;
    u8 index = (pane->head + 1 - pane->back - shown) & HISTORY_MASK;
    if (shown == TEXT_ROWS && drawn_rows == TEXT_ROWS) {
        u8 delta = (index - drawn_top) & HISTORY_MASK;
        if (delta < TEXT_ROWS)
            first = slot(delta);
        else if (delta > HISTORY_LINES - TEXT_ROWS)
            first = slot(delta - (HISTORY_LINES - TEXT_ROWS));
    }
    drawn_top = index;
    drawn_rows = shown;
    for (u8 i = 0; i < TEXT_ROWS; ++i) {
        char cell[TEXT_COLS];
        u8 width = 0;
        u8 meta = 0;
        if (i < shown) {
            const char *saved = history_row(pane, index);
            meta = saved[0];
            width = pane->width;
            if (width == TEXT_COLS)
                text_copy_row(cell, saved + 1);
            else
                memcpy(cell, saved + 1, width);
            index = (index + 1) & HISTORY_MASK;
        }
        bank_select(CACHE_BANK);
        if (width == TEXT_COLS)
            text_copy_row(CELLS[i], cell);
        else {
            memcpy(CELLS[i], cell, width);
            memset(CELLS[i] + width, ' ', TEXT_COLS - width);
        }
        ui_continued[i] = meta;
        carets[i] = -1;
    }
    pane->dirty = 0;
}

/* Only rebuild descriptors in the inactive table. An eight-scan row
   can cross the 8 KiB aperture boundary, so each scan has its own offset. */
static void publish(void)
{
    u16 base = front ? APERTURE + TAO_OFFSET : APERTURE + SECOND_TAO;
    bank_select(front ? TABLE_BANK : TABLE2);
    u32 raster = (u32)video_bank << 6;
    for (u8 i = 0; i <= TEXT_ROWS; ++i) {
        u16 y = i == TEXT_ROWS ? HEADER : TEXT_TOP + i * ROW_SCANS;
        u16 src = i == TEXT_ROWS ? header : slots[slot(i)];
        u16 flags = 5 << 10;
        if (i < TEXT_ROWS)
            flags |= (ui_continued[i] & 034) << 2;
        u16 key = src | ((flags & 0160) << 6);
        /* Palette bits PN0/1 are bits 4/5. Select bank PB with bit 15.
           Bit 6 controls the pixel format and must stay clear for text. */
        if (flags & 0100) flags ^= 0100100;
        u16 *last = &descriptors[front ^ 1][i];
        /* dy is the last scan of the cross relative to this row. Zero
           invalidates the row so a subsequent move restores its clean scans. */
        u16 dy = pointer_y + 3 - y;
        if (pointer_visible && dy < ROW_SCANS + POINTER_SCANS - 1)
            key = 0;
        if (key && *last == key)
            continue;
        *last = key;
        u32 pixels = raster + raster_offset(src) / 4;
        u16 end = src >= SHADOW ? PAGE_LINES + SHADOW + HEADER : PAGE_LINES;
        for (u8 j = 0; j < ROW_SCANS; ++j) {
            u32 out = !key && (u16)(dy - j) < POINTER_SCANS ? cursor_line(src, dy - j) : pixels;
            video_address(base + 4 * (y + j), out, flags);
            pixels += SCAN_STRIDE / 4;
            if (++src == end)
                pixels += (BANK_BYTES % SCAN_STRIDE) / 4;
        }
        keyboard_sample();
    }
    front ^= 1;
    /* Build the initial page off screen. The splash (or its fallback)
       owns the first switch from the ROM display to the console. */
    if (console_ready)
        graphics_table(CONSOLE_TAS);
}

void ui_present(void)
{
    Pane *pane = journal ? &operations : &talk;
    u8 dialog = !help_open && (!window_active || window_active == WIN_BACKGROUND);
    if (overlay || (graphics_active && !help_open))
        return;
    if (!pending && !(dialog && (header_dirty || pane->dirty)))
        return;
    u16 previous = MMIO16(UR6);
    if (dialog) {
        if (header_dirty) {
            header_dirty = 0;
            header ^= SHADOW;
            headers();
        }
        render(pane);
    } else {
        drawn_rows = 0;
    }
    for (u8 row = 0; row < TEXT_ROWS; ++row) {
        if (dialog || changed[row])
            prepare_row(row, carets[row]);
        changed[row] = 0;
    }
    publish();
    pending = 0;
    bank_restore(previous);
}

void ui_window_row(u8 row, const char *line, u8 tone, i16 caret)
{
    u16 previous = bank_window(CACHE_BANK);
    text_copy_row(CELLS[row], line);
    bank_restore(previous);
    ui_continued[row] = tone << ROLE_SHIFT;
    carets[row] = caret;
    changed[row] = pending = 1;
}

u8 ui_list_digit(u8 row)
{
    u16 previous = bank_window(CACHE_BANK);
    const char *line = CELLS[row];
    u8 digit = line[1] == ' ' && line[2] == ' ' ? line[0] : 0;
    bank_restore(previous);
    return digit;
}

void ui_window_restore(void)
{
    header_dirty = talk.dirty = operations.dirty = 1;
    drawn_rows = 0;
    editor_redraw();
}

void ui_role(u8 tone)
{
    role = tone << ROLE_SHIFT;
    if (tone == UI_COMMAND && talk.count)
        new_line(&talk, role);
    if (talk.count && !talk.col) {
        u16 previous = MMIO16(UR6);
        char *row = history_row(&talk, talk.head);
        row[0] = (row[0] & 3) | role;
        bank_restore(previous);
        talk.dirty = 1;
    }
}

void ui_put(char c)
{
    keyboard_sample();
    if (!talk.count)
        new_line(&talk, role);
    if (c == '\n') {
        new_line(&talk, role);
        return;
    }
    if (talk.col == TEXT_COLS)
        new_line(&talk, role | 1);
    u16 previous = MMIO16(UR6);
    history_row(&talk, talk.head)[1 + talk.col++] = c;
    bank_restore(previous);
    if (!talk.back)
        talk.dirty = 1;
}

void ui_write(const char *s, u16 length)
{
    while (length) {
        u8 word = 0;
        if (*s != ' ' && *s != '\n') {
            while (word < length && word <= TEXT_COLS && s[word] != ' ' && s[word] != '\n')
                ++word;
            if (word <= TEXT_COLS && talk.col && talk.col + word > TEXT_COLS)
                new_line(&talk, role | 2);
        }
        if (!word)
            word = 1;
        length -= word;
        while (word--)
            ui_put(*s++);
    }
}

void ui_text(const char *s)
{
    ui_write(s, text_length(s));
}

void ui_line(const char *s)
{
    ui_text(s);
    ui_put('\n');
}

void ui_number(u16 n)
{
    char digits[5];
    u8 used = 0;
    do {
        u16 next = n / 10;
        digits[used++] = '0' + (n - next * 10);
        n = next;
    } while (n);
    while (used)
        ui_put(digits[--used]);
}

static void pair(char *out, u8 n)
{
    out[0] = '0' + n / 10;
    out[1] = '0' + n % 10;
}

void ui_operation(const char *label, const char *detail, u16 status)
{
    char name[OPS_COLS], object[OPS_COLS];
    if ((u16)label >= APERTURE) {
        text_copy(name, label, sizeof(name));
        label = name;
    }
    if ((u16)detail >= APERTURE) {
        text_copy(object, detail, sizeof(object));
        detail = object;
    }
    u16 previous = MMIO16(UR6);
    new_line(&operations, 0);
    char *text = history_row(&operations, operations.head) + 1;
    u8 i = clock_elapsed;
    if (i)
        *text = '+';
    pair(text + i, (u8)(rtc_now >> 8));
    text[i + 2] = ':';
    pair(text + i + 3, (u8)rtc_now);
    i += 6;
    while (*label && i < OPS_COLS - 3)
        text[i++] = *label++;
    char *mark = text + OPS_COLS - 3;
    if (status == DN_OK || status == DN_DONE)
        memcpy(mark, " OK", 3);
    else if (status == DN_BUSY)
        memcpy(mark, "...", 3);
    else if (status == DN_CANCELLED)
        memcpy(mark, " --", 3);
    else {
        mark[0] = 'E';
        pair(mark + 1, status);
    }
    if (detail && *detail) {
        new_line(&operations, 0);
        text = history_row(&operations, operations.head) + 1;
        for (i = 2; i < OPS_COLS - 1 && *detail; ++i)
            text[i] = *detail++;
    }
    bank_restore(previous);
}

/* The console, Apple stream and VM4 language mode share these two bands.
   Keep the live field table in place when only the cursor or clock changes. */
extern void strip_commit(volatile u16 *dst, const u16 *src);
static void strip(u8 index, const char *text, u8 width, i16 caret)
{
    u16 y = index ? 288 : 266;
    u16 previous = MMIO16(UR6);
    u16 lines[2 * ROW_SCANS];
    strip_side[index] ^= 1;
    u16 src = strip_side[index] ? (u16)(SHADOW + STRIP_TOP + index * ROW_SCANS) : y;
    band(src, text, width, caret);
    u32 pixels = ((u32)video_bank << 6) + raster_offset(src) / 4;
    for (u8 i = 0; i < ROW_SCANS; ++i) {
        lines[2 * i] = pixels;
        lines[2 * i + 1] = (pixels >> 16) | (5 << 10) | (index ? 060 : 020);
        pixels += SCAN_STRIDE / 4;
    }
    bank_select(TABLE_BANK);
    strip_commit((volatile u16 *)(APERTURE + TAO_OFFSET + 4 * y), lines);
    bank_restore(previous);
}

void ui_input(const char *line, u8 size, u8 cursor, u8 visible)
{
    if (graphics_active && native_capture != NATIVE_LANGUAGE)
        return;
    char shown[TEXT_COLS];
    u8 start = cursor > TEXT_COLS - 3 ? cursor - (TEXT_COLS - 3) : 0;
    u8 width = 2;
    shown[0] = start ? '<' : '>';
    shown[1] = ' ';
    while (start + width - 2 < size && width < TEXT_COLS) {
        shown[width] = line[start + width - 2];
        ++width;
    }
    i16 caret = visible ? cursor - start + 2 : -1;
    strip(0, shown, width, caret);
}

void ui_status(const char *s, u32 clock)
{
    if (graphics_active && native_capture != NATIVE_LANGUAGE)
        return;
    char text[TEXT_COLS];
    u8 n = 0;
    const char *lang = language ? "РУС" : "ЛАТ";
    while (*lang)
        text[n++] = *lang++;
    if (*s) {
        text[n++] = ' ';
        text[n++] = '|';
        text[n++] = ' ';
    }
    while (*s && n < TEXT_COLS - 10)
        text[n++] = *s++;
    while (n < TEXT_COLS - 9)
        text[n++] = ' ';
    text[n++] = clock_elapsed ? '+' : ' ';
    pair(text + n, clock >> 16);
    text[n + 2] = ':';
    pair(text + n + 3, clock >> 8);
    text[n + 5] = ':';
    pair(text + n + 6, clock);
    strip(1, text, TEXT_COLS, -1);
}
