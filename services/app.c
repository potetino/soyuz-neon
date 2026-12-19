#include "runtime.h"
#include "banks.h"
#include "module.h"
#include "native.h"

enum Instruction { APP_END, APP_SAY, APP_ASK };

#define program ((u8 *)WORK_DNAP)
static u16 size, pc;
static u8 waiting, expected, active;
static u8 positive, negative, question_size;
static u16 positive_at, negative_at, question_at;

static u8 string_at(u16 *pos)
{
    if (*pos >= size)
        return 0;
    u8 n = program[(*pos)++];
    if (!n || n > size - *pos)
        return 0;
    for (u8 i = 0; i < n; ++i) {
        u8 c = program[*pos + i];
        if (c < ' ' && c != '\n')
            return 0;
    }
    *pos += n;
    return n;
}

static u8 valid_program(void)
{
    u16 pos = 5;
    for (u8 step = 0; step < 16 && pos < size; ++step) {
        u8 op = program[pos++];
        if (op == APP_END)
            return pos == size;
        if (op == APP_SAY) {
            if (!string_at(&pos))
                return 0;
        } else if (op == APP_ASK) {
            if (pos >= size || program[pos] < '0' || program[pos++] > '9')
                return 0;
            for (u8 i = 0; i < 3; ++i)
                if (!string_at(&pos))
                    return 0;
        } else {
            return 0;
        }
    }
    return 0;
}

static void say(u16 at, u8 length)
{
    ui_write((const char *)program + at, length);
    ui_put('\n');
}

static u16 start_script(u16 status, u16 previous, u16 length, const char *name)
{
    if (!status) {
        size = length;
        if (size < 6 || memcmp(program, "DNAP\1", 5) || !valid_program())
            status = DN_FORMAT;
    }
    bank_restore(previous);
    if (status)
        return status;
    pc = 5;
    waiting = 0;
    active = 1;
    ui_text("Приложение ");
    ui_line(name);
    return DN_OK;
}

u16 app_start(const FileRef *file)
{
    if (file->file.type != FT_GAME && file->file.type != FT_APP)
        return DN_DENIED;
    if (file->file.type == FT_APP && file->file.length >= 4) {
        u16 magic[2];
        u16 status = fs_read(file, 0, magic, sizeof(magic));
        if (status)
            return status;
        if (magic[0] == 0x4e44 && magic[1] == 0x5845)
            return module_call(MOD_NATIVE, NATIVE_START, (void *)file);
    }
    if (active)
        return DN_BUSY;
    u16 previous = bank_window(WORK_BANK);
    u16 status = fs_load(file, program, SECTOR_BYTES);
    return start_script(status, previous, file->file.length, file->file.name);
}

u16 app_payload(const char *name, const void *bytes, u16 length)
{
    if (active)
        return DN_BUSY;
    if (length > SECTOR_BYTES)
        return DN_FULL;
    u16 previous = bank_window(WORK_BANK);
    memcpy(program, bytes, length);
    return start_script(DN_OK, previous, length, name);
}

u16 app_step(void)
{
    if (!active)
        return DN_DONE;
    if (waiting)
        return DN_BUSY;
    u16 previous = bank_window(WORK_BANK);
    u8 op = program[pc++];
    if (op == APP_END) {
        bank_restore(previous);
        active = 0;
        ui_line("Приложение завершилось. Диалог открыт.");
        return DN_DONE;
    }
    if (op == APP_ASK)
        expected = program[pc++];
    u8 length = program[pc++];
    if (op == APP_ASK) {
        question_at = pc;
        question_size = length;
        ui_role(UI_QUESTION);
        ui_text("? ");
    }
    say(pc, length);
    pc += length;
    if (op == APP_ASK) {
        ui_role(UI_REPLY);
        positive = program[pc++];
        positive_at = pc;
        pc += positive;
        negative = program[pc++];
        negative_at = pc;
        pc += negative;
        waiting = 1;
    }
    bank_restore(previous);
    return DN_BUSY;
}

u8 app_active(void)
{
    return active;
}

u8 app_waiting(void)
{
    return waiting;
}

u8 app_question(char *out, u16 capacity)
{
    if (!capacity)
        return 0;
    u16 n = waiting ? question_size : 0;
    if (n >= capacity)
        n = capacity - 1;
    if (n) {
        u16 previous = bank_window(WORK_BANK);
        memcpy(out, program + question_at, n);
        bank_restore(previous);
    }
    out[n] = 0;
    return n;
}

u16 app_bytes(void)
{
    return active ? size : 0;
}

u16 app_answer(u8 answer)
{
    if (!waiting || answer > 9)
        return DN_INVALID;
    u16 previous = bank_window(WORK_BANK);
    if (answer == expected - '0')
        say(positive_at, positive);
    else
        say(negative_at, negative);
    bank_restore(previous);
    waiting = 0;
    return DN_OK;
}

void app_cancel(void)
{
    active = waiting = 0;
}
