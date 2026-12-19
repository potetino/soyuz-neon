#include "banks.h"
#include "module.h"
#include "knowledge.h"
#include "storage.h"

enum TestStage { TEST_RAM, TEST_IDE, TEST_FD0, TEST_FD1, TEST_CLOCK, TEST_KEY, TEST_FREE };

static u8 stage;
static u16 second, attempts;
extern const char bss_end;

static void show_memory_map(void)
{
    const volatile u16 *p = (const u16 *)STACK_FLOOR;
    while ((u16)p < STACK_TOP && *p == 0125252)
        ++p;
    ui_text(rom_map_bytes ? "ОЗУ по ПЗУ " : "Граница ОЗУ ");
    ui_number(ram_banks * 8);
    ui_line(" КиБ");
    ui_text("Ядро и экран ");
    ui_number((ARENA_PAGES + VIDEO_PAGES) * 8);
    ui_line(" КиБ");
    ui_text("Пул ");
    ui_number((arena_pages - system_pages) * 8);
    ui_line(" КиБ");
    ui_text("Свободно ");
    ui_number(bank_available() * 8);
    ui_line(" КиБ");
    ui_text("Код и данные: ");
    ui_number((u16)&bss_end - ENTRY);
    ui_line(" Б");
    ui_text("Пик стека ");
    u16 lowest = stack_min;
    if ((u16)p < lowest) lowest = (u16)p;
    ui_number(STACK_TOP - lowest);
    ui_text(" из ");
    ui_number(STACK_TOP - STACK_FLOOR);
    ui_text(" Б. Запас ");
    ui_number(lowest - STACK_FLOOR);
    ui_line(" Б");
    if (lowest - STACK_FLOOR < STACK_WARN)
        ui_line("Внимание! Мал запас стека ядра.");
}

static void show_device(const DriverPackage *driver)
{
    if (!driver->id[0]) {
        ui_line("Драйвер платы не зарегистрирован.");
        return;
    }
    u16 version;
    u16 status = driver_package_probe(driver, &version);
    if (status) {
        ui_text(driver->id);
        ui_text(". ");
        ui_line(status == DN_NO_MEDIA ? "Плата отсутствует." : "Диагностика не пройдена.");
        return;
    }
    ui_text(driver->reply);
    ui_text(" Версия ");
    ui_number(version >> 8);
    ui_put('.');
    ui_number(version & 255);
    ui_put('\n');
}

static u16 test_memory(void)
{
    BankRef ref;
    u16 status = bank_claim(BANK_DIAGNOSTICS, 1, &ref);
    if (status)
        return status;
    for (u16 pattern = 0x5555; pattern && !status; pattern = pattern == 0x5555 ? 0xaaaa : 0) {
        u16 data[32];
        for (u8 read = 0; read < 2 && !status; ++read) {
            for (u16 off = 0; off < 2048 && !status; off += sizeof(data)) {
                if (read) {
                    status = bank_read(BANK_DIAGNOSTICS, &ref, off, data, sizeof(data));
                    for (u16 i = 0; i < sizeof(data) / 2 && !status; ++i)
                        if (data[i] != (pattern ^ (off / 2 + i)))
                            status = DN_IO;
                } else {
                    for (u16 i = 0; i < sizeof(data) / 2; ++i)
                        data[i] = pattern ^ (off / 2 + i);
                    status = bank_write(BANK_DIAGNOSTICS, &ref, off, data, sizeof(data));
                }
                keyboard_sample();
            }
        }
    }
    bank_release(BANK_DIAGNOSTICS, &ref);
    return status;
}

static void result(const char *name, u16 status)
{
    ui_operation("ТЕСТ", name, status);
    ui_text(name);
    ui_line(!status ? " OK" : status == DN_NO_MEDIA ? " нет носителя" : " ошибка");
}

static u16 ram_page, ram_checked;
static u8 ram_pass;

static void ram_progress(void)
{
    ui_text("Проверено ");
    ui_number(ram_checked*8);
    ui_line(" КиБ");
}

static u16 ram_step(void)
{
    RamFault fault;
    if (ram_page>=arena_pages) {
        ram_progress();
        ui_line(ram_checked ? "Тест ОЗУ завершён. Ошибок не найдено." :
                              "Нет свободных банков. Тест не проведён.");
        return DN_DONE;
    }
    u16 rc=bank_test_free(ram_page,ram_pass,&fault);
    if (rc==DN_IO) {
        ui_text("Ошибка ОЗУ. Банк пула ");
        ui_number(ram_page-system_pages);
        ui_text(", смещение в байтах "); ui_number(fault.offset);
        ui_text(", проход "); ui_number(ram_pass+1); ui_put('\n');
        ui_text("Ожидалось "); ui_number(fault.expected);
        ui_text(", прочитано "); ui_number(fault.actual); ui_put('\n');
        ram_progress();
        return DN_DONE;
    }
    if (rc==DN_OK) {
        if (++ram_pass<4) return DN_BUSY;
        if (!(++ram_checked & 31)) ram_progress();
    } else if (rc!=DN_MISSING) {
        ui_line("Проверка прервана. Ошибка доступа к банку.");
        return DN_DONE;
    }
    ++ram_page;
    ram_pass=0;
    return DN_BUSY;
}

#include "alarm.c"

u16 module_main(u16 op, void *arg)
{
    if (op >= DIAG_ALARM && op <= DIAG_REMOVE_ALARM) {
        if (op == DIAG_RING) return alarm_tick();
        else alarm_command(arg, op);
        return DN_OK;
    }
    if (op == DIAG_DEVICE) {
        show_device(arg);
        return DN_OK;
    }
    if (op == DIAG_DRIVER_CHECK)
        return driver_package_validate(arg);
    if (op == DIAG_DRIVER_PROBE) {
        const DriverProbe *p = arg;
        return driver_package_probe(p->package, p->version);
    }
    if (op == DIAG_CONSOLE) {
        const char *line = arg;
        if (text_equal(line, "память") || text_equal(line, "mem"))
            show_memory_map();
        else if (text_equal(line, "состояние") || text_equal(line, "status"))
            ui_line(DN_BANNER ". Аварийная консоль.");
        else
            ui_line("Команды: память, состояние. УПР+Ф — выход.");
        return DN_OK;
    }
    if (op == DIAG_MEMORY) {
        show_memory_map();
        return DN_OK;
    }
    if (op == DIAG_START) {
        if (arg) {
            ram_page=system_pages;
            ram_checked=ram_pass=0;
            stage=TEST_FREE;
            ui_text("Тест ОЗУ. Свободно "); ui_number(bank_available()*8);
            ui_line(" КиБ. АР2 отменяет тест.");
            ui_line("4 прохода по свободным банкам. Занятая память пропущена.");
            return DN_OK;
        }
        ui_line("Тесты ресурсов. Чтение дисков.");
        stage = TEST_RAM;
        return DN_OK;
    }
    u8 key = (u16)arg;
    if (key == KEY_ESCAPE) {
        if (stage==TEST_FREE) ram_progress();
        ui_line("Тесты отменены.");
        return DN_DONE;
    }
    switch (stage) {
    case TEST_FREE: return ram_step();
    case TEST_RAM:
        result("ОЗУ 2 КиБ", test_memory());
        ++stage;
        break;
    case TEST_IDE:
        result("IDE/CF", fs_mount(PRIMARY));
        ++stage;
        break;
    case TEST_FD0:
        result("Диск 0 (FD0)", fs_mount(FD0_VOLUME));
        ++stage;
        break;
    case TEST_FD1:
        result("Диск 1 (FD1)", fs_mount(FD1_VOLUME));
        second = clock_seconds;
        attempts = 20000;
        ++stage;
        break;
    case TEST_CLOCK:
        if (clock_seconds == second && --attempts)
            break;
        result("Таймер ВИ53", attempts ? DN_OK : DN_TIMEOUT);
        ui_line("ВК: тест ввода. АР2: выход.");
        ++stage;
        break;
    case TEST_KEY:
        if (key == KEY_ENTER) {
            result("Клав. ВВ79", DN_OK);
            ui_line("Тесты завершены.");
            return DN_DONE;
        }
        break;
    }
    return DN_BUSY;
}
