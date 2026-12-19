#include "abi.h"
#include "book.h"
#include "correction.h"

static Knowledge *current;
static Knowledge *pending;

static u8 symbol_name(const char *name)
{
    if (!name[0] || name[KNOW_NAME - 1])
        return 0;
    for (u8 i = 0; name[i]; ++i) {
        u8 c = name[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 0xa0 && c <= 0xaf) ||
              (c >= 0xe0 && c <= 0xef) || c == '-'))
            return 0;
    }
    return 1;
}

static u8 know_valid_skill(u8 slot, const Knowledge *k)
{
    const Skill *skill = &k->skills[slot];
    if (!symbol_name(skill->name) || !skill->count || skill->count > SKILL_STEPS ||
        !skill->revision)
        return 0;
    for (u8 i = 0; i < skill->count; ++i) {
        Step s = skill->steps[i];
        switch (s.code) {
        case SK_CALL:
            if (!safe_action(s.argument))
                return 0;
            break;
        case SK_IF_ERROR_SKIP:
            if (!s.argument || i + s.argument >= skill->count)
                return 0;
            break;
        case SK_REPEAT:
            if (!i || i + 1 != skill->count || s.argument < 2 || s.argument > 3)
                return 0;
            break;
        case SK_ASK:
            if (s.argument)
                return 0;
            break;
        case SK_NOTE:
            if (s.argument >= FACTS || !k->facts[s.argument].key[0])
                return 0;
            break;
        case SK_NEST:
            if (s.argument >= slot || !k->skills[s.argument].name[0])
                return 0;
            break;
        default:
            return 0;
        }
    }
    return 1;
}

static u8 know_validate(const Knowledge *k)
{
    if (k->version != 2)
        return 0;
    for (u8 i = 0; i < ALIASES; ++i) {
        const KnowledgeAlias *a = &k->aliases[i];
        if (!a->word[0])
            continue;
        if (!symbol_name(a->word) || lex_tag(a->word) || !safe_action(a->action) || !a->revision)
            return 0;
        for (u8 j = 0; j < i; ++j)
            if (text_equal(k->aliases[j].word, a->word))
                return 0;
    }
    for (u8 i = 0; i < FACTS; ++i) {
        const Fact *f = &k->facts[i];
        if (!f->key[0])
            continue;
        if (!symbol_name(f->key) || !f->value[0] || f->value[FACT_VALUE - 1] ||
            !f->revision || f->source != 1)
            return 0;
        for (u8 j = 0; j < i; ++j)
            if (text_equal(k->facts[j].key, f->key))
                return 0;
    }
    for (u8 i = 0; i < SKILLS; ++i) {
        const Skill *s = &k->skills[i];
        if (!s->name[0])
            continue;
        if (!know_valid_skill(i, k) || lex_tag(s->name))
            return 0;
        for (u8 j = 0; j < i; ++j)
            if (text_equal(k->skills[j].name, s->name))
                return 0;
        for (u8 j = 0; j < ALIASES; ++j)
            if (text_equal(k->aliases[j].word, s->name))
                return 0;
    }
    const DriverPackage *p = &k->driver;
    if (!p->id[0])
        return 1;
    if (driver_validate(p) || !symbol_name(p->word) || lex_tag(p->word))
        return 0;
    for (u8 i = 0; i < ALIASES; ++i)
        if (text_equal(k->aliases[i].word, p->word))
            return 0;
    for (u8 i = 0; i < SKILLS; ++i)
        if (text_equal(k->skills[i].name, p->word))
            return 0;
    return 1;
}

static const char *const commands[] = {
    "", "помощь", "представься", "состояние", "память", "время", "задачи", "устройства", "носители"
};

static void describe(const Skill *skill)
{
    for (u8 i = 0; i < skill->count; ++i) {
        Step step = skill->steps[i];
        ui_number(i + 1);
        ui_text(". ");
        switch (step.code) {
        case SK_CALL: ui_line(commands[step.argument]); break;
        case SK_NOTE: ui_text("факт "); ui_line(current->facts[step.argument].key); break;
        case SK_NEST: ui_text("навык "); ui_line(current->skills[step.argument].name); break;
        case SK_ASK: ui_line("спросить подтверждение"); break;
        case SK_REPEAT: ui_text("повторить всего раз: "); ui_number(step.argument); ui_put('\n'); break;
        case SK_IF_ERROR_SKIP:
            ui_text("при ошибке пропустить шагов: "); ui_number(step.argument); ui_put('\n'); break;
        }
    }
}

static u16 report(const Phrase *p)
{
    u8 type = p->count >= 2 ? p->tags[1] : 0;
    if (type != S_SYN && type != S_SKILL && type != S_FACT) type = 0;
    if (type && p->count > 3) return DN_INVALID;
    const char *key = type && p->count == 3 ? p->words[2] : 0;
    u8 count = 0;
    if (!type) {
        if (book.live && !book.slot) {
            ui_text("Страниц "); ui_number(book.pages);
            ui_line(". Листайте командой Знания 2, Знания 3...");
        }
        ui_text("База знаний, версия ");
        ui_number(current->revision);
        ui_put('\n');
    }
    if (!type || type == S_SYN)
        for (u8 i = 0; i < ALIASES; ++i) {
            const KnowledgeAlias *a = &current->aliases[i];
            if (!a->word[0] || (key && !text_equal(a->word, key))) continue;
            ++count;
            ui_text("Синоним ");
            ui_text(a->word);
            ui_text(" = ");
            ui_line(commands[a->action]);
        }
    if (!type || type == S_FACT)
        for (u8 i = 0; i < FACTS; ++i) {
            const Fact *f = &current->facts[i];
            if (!f->key[0] || (key && !text_equal(f->key, key))) continue;
            ++count;
            ui_text(f->key);
            ui_text(" = ");
            ui_line(f->value);
        }
    if (!type || type == S_SKILL)
        for (u8 i = 0; i < SKILLS; ++i) {
            const Skill *s = &current->skills[i];
            if (!s->name[0] || (key && !text_equal(s->name, key))) continue;
            ++count;
            ui_text("Навык ");
            ui_line(s->name);
            if (key) describe(s);
        }
    if (type) {
        if (!count) ui_line(key ? "Такой записи нет." : "Список пока пуст.");
        else if (!key) {
            ui_text("Занято ");
            ui_number(count);
            ui_text(" из ");
            ui_number(type == S_SYN ? ALIASES : type == S_SKILL ? SKILLS : FACTS);
            ui_put('\n');
        }
        return DN_OK;
    }
    if (current->driver.id[0]) {
        ui_text("Плата ");
        ui_line(current->driver.id);
    }
    ui_text("Исполнено навыков: ");
    ui_number(session.experience_runs);
    ui_put('\n');
    if (session.last_fact[0]) {
        ui_text("Последний факт навыка: ");
        ui_line(session.last_fact);
    }
    return DN_OK;
}

static u16 full(void)
{
    ui_line("Нет свободных записей. Измените или забудьте одну.");
    return DN_DONE;
}

static u16 absent(void)
{
    ui_line("Такой записи нет. Для добавления скажите: Запомни.");
    return DN_DONE;
}

static u16 learn_word(const Phrase *p, u8 edit)
{
    if (p->count != 5 || p->tags[3] != S_FOR || !safe_action(p->tags[4]) ||
        text_length(p->words[2]) >= KNOW_NAME)
        return DN_INVALID;
    const char *word = p->words[2];
    if (edit) {
        for (u8 i = 0; i < ALIASES; ++i) {
            KnowledgeAlias *a = &pending->aliases[i];
            if (!text_equal(a->word, word)) continue;
            ui_text(commands[a->action]);
            ui_text(" -> ");
            ui_line(commands[p->tags[4]]);
            a->action = p->tags[4];
            if (!++a->revision) a->revision = 1;
            know_ask(CHANGE_KNOW, "Заменить синоним ", word);
            return DN_OK;
        }
        return absent();
    }
    if (know_reserved(word))
        return DN_EXISTS;
    for (u8 i = 0; i < ALIASES; ++i)
        if (!pending->aliases[i].word[0]) {
            KnowledgeAlias *a = &pending->aliases[i];
            text_copy(a->word, word, sizeof(a->word));
            a->action = p->tags[4];
            a->revision = 1;
            know_ask(CHANGE_KNOW, "Добавить синоним ", word);
            return DN_OK;
        }
    return full();
}

static u16 learn_fact(const Phrase *p, u8 remove, u8 edit)
{
    if (p->count < (remove ? 3 : 4) || text_length(p->words[2]) >= KNOW_NAME)
        return DN_INVALID;
    const char *key = p->words[2];
    i16 empty = -1, target = -1;
    for (u8 i = 0; i < FACTS; ++i) {
        if (text_equal(pending->facts[i].key, key))
            target = i;
        if (!pending->facts[i].key[0])
            empty = i;
    }
    if (edit && target < 0) return absent();
    if (remove) {
        if (p->count != 3) return DN_INVALID;
        if (target < 0)
            return DN_MISSING;
        memset(&pending->facts[target], 0, sizeof(Fact));
        if (!know_validate(pending)) return DN_DENIED;
        know_ask(CHANGE_KNOW, "Удалить факт ", key);
        return DN_OK;
    }
    u8 replace = target >= 0;
    if (target < 0)
        target = empty;
    if (target < 0)
        return full();
    Fact *f = &pending->facts[target];
    text_copy(f->key, key, sizeof(f->key));
    u8 n = 0;
    for (u8 i = 3; i < p->count; ++i) {
        u16 size = text_length(p->words[i]);
        if (n + size + (n != 0) >= FACT_VALUE)
            return DN_INVALID;
        if (n)
            f->value[n++] = ' ';
        memcpy(f->value + n, p->words[i], size);
        n += size;
    }
    memset(f->value + n, 0, sizeof(f->value) - n);
    f->source = 1;
    if (++f->revision == 0)
        f->revision = 1;
    know_ask(CHANGE_KNOW, replace ? "Заменить факт " : "Добавить факт ", key);
    return DN_OK;
}

static u16 forget(const Phrase *p)
{
    if (p->count != 3)
        return DN_INVALID;
    const char *name = p->words[2];
    if (p->tags[1] == S_SYN) {
        for (u8 i = 0; i < ALIASES; ++i)
            if (text_equal(pending->aliases[i].word, name)) {
                memset(&pending->aliases[i], 0, sizeof(KnowledgeAlias));
                know_ask(CHANGE_KNOW, "Удалить синоним ", name);
                return DN_OK;
            }
    } else if (p->tags[1] == S_SKILL) {
        for (u8 i = 0; i < SKILLS; ++i)
            if (text_equal(pending->skills[i].name, name)) {
                memset(&pending->skills[i], 0, sizeof(Skill));
                if (!know_validate(pending))
                    return DN_DENIED;
                know_ask(CHANGE_KNOW, "Удалить навык ", name);
                return DN_OK;
            }
    }
    return DN_MISSING;
}

static u16 learn_skill(const Phrase *p, u8 edit)
{
    if (p->count < 4 || text_length(p->words[2]) >= KNOW_NAME)
        return DN_INVALID;
    const char *name = p->words[2];
    if (!edit && know_reserved(name))
        return DN_EXISTS;
    u8 slot = 0;
    while (slot < SKILLS && (edit ? !text_equal(pending->skills[slot].name, name) :
                                    pending->skills[slot].name[0] != 0))
        ++slot;
    if (slot == SKILLS)
        return edit ? absent() : full();
    Skill *skill = &pending->skills[slot];
    u8 revision = skill->revision + 1;
    memset(skill, 0, sizeof(*skill));
    text_copy(skill->name, name, sizeof(skill->name));
    skill->revision = revision ? revision : 1;
    for (u8 i = 3; i < p->count; ++i) {
        if (p->tags[i] == S_AND || p->tags[i] == S_SOURCE)
            continue;
        if (skill->count == SKILL_STEPS)
            return DN_INVALID;
        Step *step = &skill->steps[skill->count++];
        if (safe_action(p->tags[i]) || p->tags[i] == S_DISK) {
            step->code = SK_CALL;
            step->argument = p->tags[i] == S_DISK ? A_VOLUMES : p->tags[i];
        } else if (text_equal(p->words[i], "дважды")) {
            step->code = SK_REPEAT;
            step->argument = 2;
        } else if (text_equal(p->words[i], "спроси")) {
            step->code = SK_ASK;
            step->argument = 0;
        } else if (text_equal(p->words[i], "если-ошибка")) {
            step->code = SK_IF_ERROR_SKIP;
            step->argument = 1;
        } else if (p->tags[i] == S_FACT && i + 1 < p->count) {
            u8 fact = 0;
            ++i;
            while (fact < FACTS && !text_equal(p->words[i], current->facts[fact].key))
                ++fact;
            if (fact >= FACTS)
                return DN_MISSING;
            step->code = SK_NOTE;
            step->argument = fact;
        } else {
            u8 prior = 0;
            while (prior < slot && !text_equal(p->words[i], current->skills[prior].name))
                ++prior;
            if (prior == slot)
                return DN_INVALID;
            step->code = SK_NEST;
            step->argument = prior;
        }
    }
    if (!know_valid_skill(slot, pending))
        return DN_INVALID;
    know_ask(CHANGE_KNOW, edit ? "Заменить навык " : "Добавить навык ", name);
    return DN_OK;
}

static u16 update(u16 op, const Phrase *p)
{
    if (op == LEARN_FORGET && p->count >= 3)
        return p->tags[1] == S_FACT ? learn_fact(p, 1, 0) : forget(p);
    if (op == LEARN_ADD && p->count >= 2) {
        u8 edit = text_equal(p->words[0], "измени") || text_equal(p->words[0], "замени");
        if (p->tags[1] == S_FACT) return learn_fact(p, 0, edit);
        if (p->tags[1] == S_SYN) return learn_word(p, edit);
        if (p->tags[1] == S_SKILL) return learn_skill(p, edit);
    }
    return DN_INVALID;
}

static u16 find_package(const char *word, FileRef *ref)
{
    if (text_length(word) >= NAME_CAP)
        return DN_INVALID;
    char name[NAME_CAP] = {0};
    for (u8 i = 0; word[i]; ++i)
        name[i] = upper(word[i]);
    if (!fs_name(name))
        return DN_INVALID;
    fs_mount(FD0_VOLUME);
    u16 status = fs_lookup(FD0_VOLUME, name, ref);
    return status ? fs_lookup(PRIMARY, name, ref) : DN_OK;
}

static u16 install(const char *word)
{
    FileRef ref;
    u16 status = find_package(word, &ref);
    if (status) {
        ui_line("Драйвер не найден. Укажите файл пакета.");
        return DN_DONE;
    }
    if (ref.file.type != FT_DRIVER || ref.file.length != sizeof(DriverPackage))
        return DN_FORMAT;
    DriverPackage *p = &pending->driver;
    status = fs_load(&ref, p, sizeof(*p));
    if (!status)
        status = driver_validate(p);
    if (status == DN_EXISTS || (!status && current->driver.id[0])) {
        ui_line("Конфликт ресурсов платы.");
        return DN_DONE;
    }
    if (status)
        return status;
    if (know_reserved(p->word))
        return DN_EXISTS;
    u16 version;
    status = driver_probe(p, &version);
    if (status) {
        ui_line(status == DN_NO_MEDIA ? "Плата не обнаружена. Пакет не активирован."
                                     : "Диагностика платы не пройдена.");
        return DN_DONE;
    }
    know_ask(CHANGE_DRIVER, "Диагностика успешна. Подключить ", p->id);
    return DN_OK;
}

static u16 import(const char *word)
{
    FileRef ref;
    Export *incoming = (void *)abi_mailbox.buffer.bytes;
    u16 status = find_package(word, &ref);
    if (status)
        return status;
    u16 length = ref.file.length;
    if (ref.file.length != sizeof(*incoming) && ref.file.length != sizeof(LegacyKnowledge) + 10)
        return DN_FORMAT;
    status = fs_load(&ref, incoming, sizeof(*incoming));
    if (status)
        return status;
    if (incoming->magic[0] != 0x4e44 || incoming->magic[1] != 0x464b ||
        incoming->version != 1 || incoming->bytes != length - 10 ||
        ((u16 *)incoming)[length / 2 - 1] != crc16(CRC_START, incoming, length - 2))
        return DN_FORMAT;
    if (length == sizeof(*incoming))
        *pending = incoming->body;
    else {
        if (incoming->body.version != 1) return DN_FORMAT;
        know_upgrade(pending, (const void *)&incoming->body);
    }
    if (!know_validate(pending)) return DN_FORMAT;
    know_ask(pending->driver.id[0] ? CHANGE_DRIVER : CHANGE_KNOW, "Заменить базу знаний из ", ref.file.name);
    return DN_OK;
}

static u16 export(void)
{
    text_copy(abi_mailbox.name, KNOW_FILE, sizeof(abi_mailbox.name));
    abi_mailbox.volume = PRIMARY;
    abi_mailbox.length = know_snapshot();
    abi_mailbox.flags = CALL_APPROVED;
    return service(WRITE);
}

static u16 edit(const Phrase *p, Store *store, u8 action)
{
    u8 reset = (action == A_CLEAR || action == A_UNDO) && p->count == 4 &&
        p->tags[1] == S_SYN && p->tags[2] == S_AND && p->tags[3] == S_SKILL;
    u8 remove_knowledge = action == A_CLEAR && p->count >= 3 &&
        (p->tags[1] == S_FACT || p->tags[1] == S_SYN || p->tags[1] == S_SKILL);
    *pending = *current;
    u16 status = DN_INVALID;
    if (reset) {
        memset(pending->aliases, 0, sizeof(pending->aliases));
        memset(pending->skills, 0, sizeof(pending->skills));
        know_ask(CHANGE_RESET, "Удалить все выученные слова и навыки", "");
        status = DN_OK;
    } else if (remove_knowledge || action == A_LEARN) {
        status = update(remove_knowledge ? LEARN_FORGET : LEARN_ADD, p);
    } else if (action == A_INSTALL)
        status = p->count < 2 ? DN_MISSING : install(p->words[1]);
    else if (action == A_REMOVE) {
        status = DN_MISSING;
        if (current->driver.id[0]) {
            memset(&pending->driver, 0, sizeof(pending->driver));
            know_ask(CHANGE_KNOW, "Отключить ", current->driver.id);
            status = DN_OK;
        }
    } else if (action == A_UNDO) {
        if (book.live) {
            Knowledge *save=current, *copy=pending;
            book.draft=pending;
            status=module_call(MOD_BOOK,BOOK_PREVIOUS,&book);
            current=save; pending=copy;
            if (!status) know_ask(CHANGE_UNDO,"Восстановить ","предыдущие знания");
            return status;
        }
        status = store_previous(store, pending, sizeof(*pending));
        if (status == DN_MISSING && store->loaded && store->generation == 1) {
            memset(pending, 0, sizeof(*pending));
            pending->version = 2;
            status = DN_OK;
        }
        if (!status) {
            if (know_validate(pending))
                know_ask(pending->driver.id[0] ? CHANGE_DRIVER : CHANGE_KNOW, "Восстановить ", "предыдущие знания");
            else
                status = DN_FORMAT;
        }
    } else if (action == A_IMPORT && p->count == 2)
        status = book.live ? DN_UNSUPPORTED : import(p->words[1]);
    else if (action == A_EXPORT) {
        if (book.live) ui_line("Экспортируется только основная страница.");
        know_ask(CHANGE_EXPORT, "Записать на IDE/CF ", KNOW_FILE);
        status = DN_OK;
    }
    return status;
}

static u16 commit(Store *store, u8 op)
{
    if (op == CHANGE_EXPORT) {
        u16 status = export();
        if (!status) ui_line("Записан " KNOW_FILE ".");
        return status;
    }
    if ((op != CHANGE_KNOW && op != CHANGE_DRIVER && op != CHANGE_RESET && op != CHANGE_UNDO) ||
        !know_validate(pending)) return DN_FORMAT;
    if (op == CHANGE_DRIVER || (op==CHANGE_UNDO && pending->driver.id[0])) {
        u16 version;
        u16 status = driver_probe(&pending->driver, &version);
        if (status) return status;
    }
    if (op!=CHANGE_UNDO) pending->revision = current->revision + 1;
    book.draft=pending; book.reset=op==CHANGE_RESET;
    u16 status = book.live || book.slot ?
        module_call(MOD_BOOK,op==CHANGE_UNDO?BOOK_UNDO:BOOK_SAVE,&book) :
        store_save(store, pending, sizeof(*pending));
    if (status) return status;
    *current = *pending;
    module_call(MOD_UNDERSTAND, RESET_HINT, 0);
    ui_line(op == CHANGE_RESET ? "Словари и навыки сброшены. Факты сохранены." :
            "Изменение знаний сохранено.");
    return DN_OK;
}

u16 module_main(u16 op, void *arg)
{
    const LearningRequest *r = arg;
    current = r->current;
    pending = r->pending;
    switch (op) {
    case LEARN_VALIDATE: return know_validate(current) ? DN_OK : DN_FORMAT;
    case LEARN_REPORT: return report(r->phrase);
    case LEARN_EDIT: return edit(r->phrase, r->store, r->action);
    case LEARN_COMMIT: return commit(r->store, r->action);
    default: return DN_INVALID;
    }
}
