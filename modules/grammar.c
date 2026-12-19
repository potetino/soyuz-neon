#include "language.h"
#include "system_tools.h"
#include "dialogue.h"
#include "module.h"
#include "abi.h"
#include "tools_ui.h"
#include "runtime.h"
#include "knowledge.h"

#define CALL abi_mailbox

static u8 letter(u8 c)
{
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
        (c >= 0xa0 && c <= 0xaf) || (c >= 0xe0 && c <= 0xef) || c == 0xf1 || c == '_';
}

static u8 parse_phrase(const char *line, Phrase *out)
{
    memset(out, 0, sizeof(*out));
    u8 n = 0;
    for (; *line; ++line) {
        u8 c = (*line == 0xf0 || *line == 0xf1) ? 0xf1 : lower(*line);
        u8 next = lower(line[1]);
        if (letter(c) || ((c == '.' || c == '-') && n && letter(next)) ||
            (!n && c == '-' && next >= '0' && next <= '9')) {
            if (out->count == TOKEN_CAP || n == WORD_CAP - 1)
                return 0;
            out->words[out->count][n++] = c;
        } else if (n) {
            ++out->count;
            n = 0;
        }
    }
    if (n)
        ++out->count;
    for (u8 i = 0; i < out->count; ++i) {
        char *word = out->words[i];
        const char *p = word;
        while (*p && *p != '.')
            ++p;
        if (!*p)
            for (char *c = word; *c; ++c)
                if (*c == 0xf1)
                    *c = 'е';
        out->tags[i] = lex_tag(word);
    }
    return 1;
}

static u8 ordinal(u8 tag)
{
    return tag >= S_ORD1 && tag <= S_ORD8 ? tag - S_ORD1 + 1 : 0;
}

static u8 fileword(const char *word, char *name)
{
    u8 dot = 0;
    u16 n = text_length(word);
    if (n >= NAME_CAP)
        return 0;
    for (u8 i = 0; i <= n; ++i) {
        name[i] = upper(word[i]);
        if (word[i] == '.')
            dot = 1;
    }
    return dot && fs_name(name);
}

static void assign(u8 *value, u8 next, u8 empty, Goal *g)
{
    if (*value != empty && *value != next)
        g->conflict = 1;
    *value = next;
}

static void parse_goal(const Phrase *p, Goal *g)
{
    memset(g, 0, sizeof(*g));
    g->volume = g->target_volume = NO_VOLUME;
    u8 destination_name = 0, part = 0, disk_word = 0, topic = 0, query = 0, hint = 0;
    u8 tour = 0;
    for (u8 i = 0; i < p->count; ++i) {
        u8 tag = p->tags[i];
        if (tag == A_LIST) {
            query = 1;
        } else if (tag == A_HELP && text_equal(p->words[i], "подскажи")) {
            hint = 1;
        } else if (tag && tag <= ACTION_END) {
            assign(&g->action, tag, A_NONE, g);
        }
    }
    if (!g->action)
        g->action = query ? A_LIST : hint ? A_HELP : A_NONE;
    else if (query && g->action != A_HELP && g->action != A_SELF &&
             g->action != A_STATUS && g->action != A_MEMORY && g->action != A_TIME &&
             g->action != A_TASKS && g->action != A_DEVICES && g->action != A_VOLUMES &&
             g->action != A_KNOW && g->action != A_READ)
        g->conflict = 1;

    for (u8 i = 0; i < p->count; ++i) {
        u8 tag = p->tags[i], order = ordinal(tag);
        u8 before = i ? p->tags[i - 1] : 0;
        u8 after = i + 1 < p->count ? p->tags[i + 1] : 0;
        if (tag == S_SOURCE || tag == S_DEST)
            part = tag == S_DEST;
        if (tag == S_AS)
            destination_name = 1;
        u8 *volume = g->action == A_COPY && part ? &g->target_volume : &g->volume;
        if (tag == S_SYSTEM_DISK || tag == S_FD0 || tag == S_FD1) {
            u8 device = tag == S_SYSTEM_DISK ? PRIMARY : tag == S_FD0 ? FD0_VOLUME : FD1_VOLUME;
            assign(volume, device, NO_VOLUME, g);
        } else if ((order || tag == S_NUM0) && (before == S_DISK || after == S_DISK)) {
            if (order > 1)
                g->conflict = 1;
            else
                assign(volume, FD0_VOLUME + order, NO_VOLUME, g);
        } else if (order)
            assign(&g->ordinal, order, 0, g);
        if (tag == S_REF)
            g->reference = 1;
        if (tag == S_TOUR)
            tour = 1;
        if (tag == S_DISK)
            disk_word = 1;
        if (tag == S_FILE || tag == S_APP || tag == S_GAME)
            topic = tag;
        if (!tag) {
            char name[NAME_CAP] = {0};
            u8 slot = destination_name || g->name[0][0];
            if (!g->name[slot][0] && fileword(p->words[i], name))
                memcpy(g->name[slot], name, NAME_CAP);
            else
                g->unknown = i + 1;
        }
    }
    if ((g->ordinal && g->name[0][0]) ||
        (g->name[1][0] && g->action != A_COPY && g->action != A_RENAME))
        g->conflict = 1;
    if (g->action == A_USE && g->ordinal)
        g->conflict = 1;
    if (g->volume != NO_VOLUME && !g->name[0][0] && !g->reference &&
        (g->action == A_NONE || g->action == A_READ))
        g->action = A_LIST;
    if (!topic && disk_word && g->volume == NO_VOLUME)
        topic = S_DISK;
    g->action = lex_rule(g->action, topic);
    if (tour && (!g->action || g->action == A_RUN)) {
        if (g->name[0][0] || g->ordinal || g->reference)
            g->conflict = 1;
        else {
            g->action = A_RUN;
            text_copy(g->name[0], "TOUR.DNX", NAME_CAP);
            if (g->volume == NO_VOLUME)
                g->volume = PRIMARY;
        }
    }
    g->filter = topic == S_GAME ? FT_GAME : topic == S_APP ? FT_APP : 0;
}

static u8 confirm(const Phrase *phrase)
{
    u8 choice = REPLY_UNKNOWN, negative = 0;
    for (u8 i = 0; i < phrase->count; ++i) {
        u8 tag = phrase->tags[i];
        u8 next;
        if (tag == S_NEGATE) {
            negative = 1;
            continue;
        }
        if (tag == S_IGNORE || tag == S_REPLY)
            continue;
        if (tag == A_YES)
            next = REPLY_YES;
        else if (tag == A_NO || tag == A_CANCEL)
            next = REPLY_NO;
        else
            return REPLY_UNKNOWN;
        if (choice && next != choice)
            return REPLY_UNKNOWN;
        choice = next;
    }
    if (negative && choice == REPLY_YES)
        return REPLY_UNKNOWN;
    return negative ? REPLY_NO : choice;
}

static u8 number(const Phrase *phrase)
{
    u8 answer = 255;
    for (u8 i = 0; i < phrase->count; ++i) {
        const char *word = phrase->words[i];
        u8 tag = phrase->tags[i];
        if (tag == S_IGNORE || tag == S_REPLY)
            continue;
        if (answer != 255)
            return 255;
        if (word[0] >= '0' && word[0] <= '9' && !word[1])
            answer = word[0] - '0';
        else if (tag >= S_ORD1 && tag <= S_ORD8)
            answer = ordinal(tag);
        else if (tag == S_NUM0 || tag == S_NUM9)
            answer = tag == S_NUM9 ? 9 : 0;
        else
            return 255;
    }
    return answer;
}

static void volume_line(u8 volume, u16 status)
{
    ui_text(volume_name(volume));
    ui_text(volume == PRIMARY ? "  " : volume == FD0_VOLUME ?
            " (Дискета 0, FD0)  " : " (Дискета 1, FD1)  ");
    if (!status)
        ui_line(!volume_end(volume, V2_ACCESS) ? "DNFS, чтение и запись" : "DNFS, чтение");
    else if (status == DN_UNSUPPORTED)
        ui_line("ожидает опроса");
    else
        dialog_report(status);
}

static void volumes(u8 refresh)
{
    if (refresh) {
        fs_mount(PRIMARY);
        fs_mount(FD0_VOLUME);
        fs_mount(FD1_VOLUME);
    }
    service(VOLLIST);
    volume_line(PRIMARY, CALL.info[0]);
    volume_line(FD0_VOLUME, CALL.info[1]);
    volume_line(FD1_VOLUME, CALL.info[3]);
    VolumeRequest info;
    if (!CALL.info[0] && !volume_call(V2_INFO, &info)) {
        ui_text("Свободно на IDE/CF: ");
        tool_number(info.offset);
        ui_line(" блоков по 512 Б.");
    }
}

static void state(void)
{
    ui_text(DN_BANNER ". ");
    ui_line(safe_mode ? "Безопасный режим." : "Диалог готов.");
    show_memory();
    volumes(0);
    ui_text("Текущий диск: ");
    ui_text(volume_name(session.volume));
    ui_put('\n');
}

static void tasks(void)
{
    service(TASKLIST);
    ui_line("1  Диалог");
    ui_line("2  Фоновый монитор");
    if (CALL.info[1])
        ui_line("3  Копирование DNFS");
    if (CALL.info[2])
        ui_line("4  Приложение DN");
    if (CALL.info[3]) {
        ui_text("Нативных задач ");
        ui_number(CALL.info[3]);
        ui_put('\n');
    }
}

static void time_now(void)
{
    service(CLOCK);
    if (CALL.info[3]) {
        ui_line("Часы не установлены. От запуска прошло");
        ui_put('+');
    }
    for (u8 i = 0; i < 3; ++i) {
        if (i)
            ui_put(':');
        if (CALL.info[i] < 10)
            ui_put('0');
        ui_number(CALL.info[i]);
    }
    ui_put('\n');
}

static u8 greeting_separator(u8 ch)
{
    return ch == ' ' || ch == ',' || ch == '.' || ch == '!' || ch == '?';
}

static const char *greeting_match(const char *line, const char *phrase)
{
    for (; *phrase; ++phrase) {
        if (*phrase == ' ') {
            if (*line != ' ')
                return 0;
            do { ++line; } while (*line == ' ');
        } else if (lower(*line) != (u8)*phrase) {
            return 0;
        } else {
            ++line;
        }
    }
    if (*line && !greeting_separator(*line))
        return 0;
    while (greeting_separator(*line))
        ++line;
    return line;
}

static u16 greeting(const char *line)
{
    static const struct {
        const char *phrase, *reply;
    } greetings[] = {
        {"привет", "Привет!"},
        {"приветик", "Привет!"}, {"привед", "Привет!"}, {"прив", "Привет!"},
        {"здаров", "Привет!"}, {"здрасьте", "Здравствуйте!"}, {"здрасте", "Здравствуйте!"},
        {"доброй ночи", "Здравствуйте!"}, {"приветики", "Привет!"},
        {"здорово", "Привет!"},
        {"здарова", "Привет!"},
        {"здарово", "Привет!"},
        {"салют", "Привет!"},
        {"хай", "Привет!"},
        {"здравствуй", "Здравствуйте!"},
        {"здравствуйте", "Здравствуйте!"},
        {"приветствую", "Здравствуйте!"},
        {"доброго времени суток", "Здравствуйте!"},
        {"доброе утро", "Доброе утро!"},
        {"добрый день", "Добрый день!"},
        {"добрый вечер", "Добрый вечер!"},
        {"hello", 0}, {"hi", 0}, {"hey", 0},
    };
    while (*line == ' ')
        ++line;
    for (u8 i = 0; i < sizeof(greetings) / sizeof(greetings[0]); ++i) {
        const char *tail = greeting_match(line, greetings[i].phrase);
        if (!tail)
            continue;
        if (*tail) {
            const char *address = greeting_match(tail, "неон");
            if (!address)
                address = greeting_match(tail, "neon");
            if (!address || *address)
                continue;
        }
        if (greetings[i].reply) {
            ui_line(greetings[i].reply);
            ui_line("Я операционная система для управления");
            ui_line("компьютером на естественном языке.");
            ui_line("Попробуйте «Выведи программы» или «Запусти обучение».");
        } else {
            ui_line("Hello! I'm a natural-language operating system.");
            ui_line("Try \"show programs\".");
        }
        return DN_OK;
    }
    return DN_UNHANDLED;
}

static void card_capacity(void)
{
    u16 low, high;
    if (disk_identify(&low, &high, 0)) {
        ui_line("Ёмкость ATA не получена.");
        return;
    }
    ui_text("Ёмкость ATA ");
    if (!high && low < 2048) {
        ui_number(low / 2);
        ui_line(" КиБ");
    } else if (high < 2048) {
        ui_number((high << 5) | (low >> 11));
        ui_put('.');
        ui_number(((low & 2047) * 10) >> 11);
        ui_line(" МиБ");
    } else {
        ui_number(high >> 5);
        ui_line(" ГиБ");
    }
}

static void resources(void)
{
    ui_line("РЕСУРСЫ");
    ui_text("1 ОЗУ ");
    ui_number(ram_banks * 8);
    ui_line(rom_map_bytes ? " КиБ по ПЗУ" : " КиБ граница");
    ui_text("2 IDE/CF ");
    if (fs_health(PRIMARY)) {
        ui_line("ошибка тома");
    } else if (safe_mode) {
        ui_line("только чтение");
    } else {
        VolumeRequest info;
        if (volume_call(V2_MOUNT, 0) || volume_call(V2_INFO, &info)) {
            ui_line("объём недоступен");
        } else {
            tool_number(info.offset >> 1);
            ui_line(info.offset & 1 ? ".5 КиБ свободно" : " КиБ свободно");
        }
    }
    ui_line("3 Диск 0 (FD0)");
    ui_text("4 Часы ");
    ui_line(clock_manual == CLOCK_NETWORK ? "Сеть" : clock_manual ? "Вручную" : clock_elapsed ? "ВИ53" : "RTC");
    ui_line("5 Экран, ввод, платы\n6 Тесты\n7 Диск 1 (FD1)");
    ui_text("Текущий диск ");
    ui_text(volume_name(session.volume));
    ui_line("\nНомер + ВК или команда");
}

static void list(const Goal *goal)
{
    u8 volume = goal->volume == NO_VOLUME ? session.volume : goal->volume;
    u16 status = fs_mount(volume);
    if (status) {
        dialog_report(status);
        return;
    }
    session.count = session.selected = 0;
    session.volume = volume;
    ui_text(volume_name(volume));
    ui_line(goal->filter == FT_GAME ? " / игры" : " / каталог");
    u16 after = 0;
    for (u8 i = 0; i < CATALOG_COUNT; ++i) {
        if (fs_next_reference(volume, &after, &CALL.ref))
            break;
        if (CALL.ref.file.flags & FF_SYSTEM)
            continue;
        if (goal->filter && CALL.ref.file.type != goal->filter)
            continue;
        if (session.count == RESULT_LIMIT) {
            ui_line("Показаны первые восемь объектов.");
            break;
        }
        session.results[session.count++] = CALL.ref;
        ui_number(session.count);
        ui_text("   ");
        ui_text(CALL.ref.file.name);
        ui_text("   ");
        ui_number(CALL.ref.file.length);
        ui_line(" Б");
    }
    /* Directories and large packages have no 16-bit FileRef. Show them
       separately so numeric selection still refers to session.results. */
    u8 listed = session.count;
    if (!goal->filter) {
        VolumeRequest entry = {0};
        while (listed < CATALOG_COUNT && !volume_on(volume, V2_NEXT, &entry)) {
            if (entry.kind == V2_DIRECTORY) {
                ui_text("    /");
                ui_line(entry.name);
            } else if (entry.bytes > 65535UL) {
                ui_text("    ");
                ui_text(entry.name);
                ui_text("   ");
                tool_number(entry.bytes);
                ui_line(" Б");
            } else
                continue;
            ++listed;
        }
    }
    if (!listed)
        ui_line("Подходящих файлов нет.");
    ui_operation("СПИСОК", volume == PRIMARY ? "IDE/CF" : volume == FD0_VOLUME ? "FD0" : "FD1", DN_OK);
    dialog_persist();
}

static u16 read_file(const FileRef *ref)
{
    if (ref->file.type != FT_TEXT || ref->file.length > SECTOR_BYTES) {
        ui_line("Диалог читает текстовые файлы до 512 Б.");
        return DN_OK;
    }
    CALL.ref = *ref;
    u16 status = service(OPEN);
    if (status)
        return status;
    CALL.slot = CALL.value;
    CALL.length = ref->file.length;
    CALL.offset = 0;
    status = service(READ);
    service(CLOSE);
    if (!status && crc16(CRC_START, CALL.buffer.bytes, CALL.length) != ref->file.crc)
        status = DN_CRC;
    if (status == DN_CRC)
        ui_operation("CRC", ref->file.name, status);
    if (status)
        return status;
    for (u16 i = 0; i < CALL.length; ++i) {
        u8 c = CALL.buffer.bytes[i];
        if (c >= ' ' || c == '\n')
            ui_put(c);
    }
    if (!CALL.length || CALL.buffer.bytes[CALL.length - 1] != '\n')
        ui_put('\n');
    return DN_DONE;
}

static u16 report(u16 item)
{
    switch (item) {
    case REPORT_HELP: show_help(); break;
    case REPORT_STATE: state(); break;
    case REPORT_VOLUMES: volumes(1); break;
    case REPORT_VOLUMES_CACHED: volumes(0); break;
    case REPORT_TASKS: tasks(); break;
    case REPORT_TIME: time_now(); break;
    case REPORT_ATA: card_capacity(); break;
    case REPORT_RESOURCES: resources(); break;
    default: return DN_INVALID;
    }
    return DN_OK;
}

static u16 resource_command(const Phrase *phrase)
{
    static u8 menu;
    const char *word = phrase->words[0];
    u8 history = 0, query = 0;
    for (u8 i = 0; i < phrase->count && i < 2; ++i) {
        history |= phrase->tags[i] == S_HISTORY;
        query |= phrase->tags[i] == A_LIST;
    }
    if (history && (phrase->count == 1 || (phrase->count == 2 && query))) {
        ui_journal(1);
        return DN_OK;
    }
    if (phrase->count == 1 && text_equal(word, "ресурсы")) {
        menu = 1;
        resources();
        return DN_OK;
    }
    if (phrase->count == 1 && text_equal(word, "тесты")) {
        resource_tests_start();
        return DN_OK;
    }
    if (phrase->count != 1 || !menu || word[1] || word[0] < '1' || word[0] > '7') {
        menu = 0;
        return DN_UNHANDLED;
    }
    Goal goal = {0};
    switch (word[0]) {
    case '1': show_memory(); break;
    case '2':
        card_capacity();
        goal.volume = PRIMARY;
        list(&goal);
        if (!fs_health(PRIMARY)) {
            ui_line("Том DNFS v2");
            ui_line("«Прочитай» для чтения.");
            if (!safe_mode)
                ui_line("«Скопируй», «переименуй», «удали».");
        }
        break;
    case '3': case '7':
        goal.volume = word[0] == '3' ? FD0_VOLUME : FD1_VOLUME;
        list(&goal);
        if (!fs_health(goal.volume))
            ui_line("«Прочитай» или «запусти».");
        break;
    case '4':
        ui_text("Источник ");
        ui_line(clock_manual == CLOCK_NETWORK ? "Сеть" : clock_manual ? "Вручную" : clock_elapsed ? "ВИ53" : "RTC");
        time_now();
        break;
    case '5':
        know_dispatch(A_DEVICES);
        ui_line("НР+АЛФ меняет РУС/ЛАТ.");
        break;
    case '6': resource_tests_start(); break;
    }
    return DN_OK;
}

u16 module_main(u16 op, void *arg)
{
    if (op == LANG_GREETING)
        return greeting(arg);
    if (op == LANG_RESOURCE)
        return resource_command(arg);
    if (op == LANG_READ_FILE)
        return read_file(arg);
    if (op == LANG_EDIT_PROMPT) {
        ui_role(UI_QUESTION);
        if ((u16)arg == COPY) ui_text("Разрешить перезапись ");
        else if ((u16)arg == DELETE) ui_text("Разрешить удаление ");
        else {
            ui_text("Переименовать ");
            ui_text(CALL.ref.file.name);
            ui_text(" в ");
        }
        ui_text(CALL.name);
        ui_text(" на ");
        ui_text(volume_name(CALL.volume));
        ui_line("?");
        ui_line("Введите да или нет.");
        ui_role(UI_REPLY);
        return DN_OK;
    }
    if (op == LANG_PROBE)
        return DN_OK;
    if (op == LANG_PHRASE) {
        PhraseInput *input = arg;
        return parse_phrase(input->line, input->phrase) ? DN_OK : DN_INVALID;
    }
    if (op == LANG_GOAL) {
        GoalInput *input = arg;
        parse_goal(input->phrase, input->goal);
        return DN_OK;
    }
    if (op == LANG_LIST) {
        list(arg);
        return DN_OK;
    }
    if (op == LANG_REPORT)
        return report((u16)arg);
    AnswerInput *input = arg;
    if (op == LANG_CONFIRM)
        input->answer = confirm(input->source);
    else if (op == LANG_NUMBER)
        input->answer = number(input->source);
    else if (op == LANG_REPLY) {
        Phrase phrase;
        input->answer = parse_phrase(input->source, &phrase) ? confirm(&phrase) : REPLY_UNKNOWN;
    } else
        return DN_INVALID;
    return DN_OK;
}
