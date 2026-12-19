#include "abi.h"
#include "banks.h"
#include "learning.h"
#include "wordbank.h"

#include "book.h"
Book book;
static Knowledge base, *view=&base;
#define active (*view)
static Store store = {.base = 4, .magic = 0x424b};
static Frame frames[SKILLS];
static u8 change, skill_depth, skill_pause, skill_budget;
static u16 skill_last;
static char skill_fact[KNOW_NAME];

static u8 name_used(const Knowledge *k, const char *name)
{
    if (lex_tag(name))
        return 1;
    for (u8 i = 0; i < ALIASES; ++i)
        if (text_equal(k->aliases[i].word, name))
            return 1;
    for (u8 i = 0; i < SKILLS; ++i)
        if (text_equal(k->skills[i].name, name))
            return 1;
    return text_equal(k->driver.word, name);
}

u8 know_reserved(const char *word)
{
    return name_used(&base, word) || (view!=&base && name_used(view,word));
}

void know_upgrade(Knowledge *out, const LegacyKnowledge *old)
{
    memset(out, 0, sizeof(*out));
    out->version = 2;
    out->revision = old->revision;
    memcpy(out->aliases, old->aliases, sizeof(old->aliases));
    memcpy(out->facts, old->facts, sizeof(old->facts));
    memcpy(out->skills, old->skills, sizeof(old->skills));
    out->driver = old->driver;
}

static u16 learning(u16 op, const Phrase *p, u8 action, Knowledge *pending)
{
    LearningRequest request = {&active, pending, p, &store, action};
    u16 result = module_call(MOD_LEARNING, op, &request);
    module_drop(MOD_LEARNING);
    return result;
}

u16 know_load(void)
{
    u16 status = store_load(&store, &active, sizeof(active));
    if (!status)
        status = learning(LEARN_VALIDATE, 0, 0, 0);
    if (status) {
        memset(&active, 0, sizeof(active));
        active.version = 2;
    }
    book.base=&base;
    book.legacy=&store;
    if (!status || status==DN_MISSING) {
        u16 s=module_call(MOD_BOOK,BOOK_INIT,&book);
        if (s && s!=DN_MISSING) {
            status=s;
            memset(&base,0,sizeof(base));
            base.version=2;
        }
        if (!book.live) module_drop(MOD_BOOK);
    }
    return status;
}

u8 know_alias(const char *word)
{
    for (u8 i = 0; i < ALIASES; ++i)
        if (active.aliases[i].word[0] && text_equal(active.aliases[i].word, word))
            return active.aliases[i].action;
    if (!safe_mode && (dictionary.layers[0].pages || dictionary.layers[1].pages)) {
        dictionary.key=word;
        u16 err=module_call(MOD_LEX_START,DICT_FIND,&dictionary);
        if (ram_banks<256) module_drop(MOD_LEX_START);
        if (!err) return dictionary.action;
    }
    return 0;
}

static void know_device(void)
{
    u16 status = module_call(MOD_DIAGNOSTICS, DIAG_DEVICE, &active.driver);
    if (status) dialog_report(status);
}

void know_ask(u8 operation, const char *label, const char *name)
{
    ui_text(label);
    ui_text(name);
    ui_line("?");
    ui_line("Введите да или нет.");
    change = operation;
}

u16 know_snapshot(void)
{
    Export *out = (void *)abi_mailbox.buffer.bytes;
    memset(out, 0, sizeof(*out));
    out->magic[0] = 0x4e44;
    out->magic[1] = 0x464b;
    out->version = 1;
    out->bytes = sizeof(Knowledge);
    out->body = base;
    out->crc = crc16(CRC_START, out, offsetof(Export, crc));
    return sizeof(*out);
}

/* Nothing in the UR6 aperture may survive a module transition. Keep the
   proposed record in WORK_BANK between prompts, with an independent CRC.
   Only cold operations allocate a fixed-address temporary on the stack. */
_Static_assert(WORK_DRAFT + sizeof(Knowledge) <= WORK_CF_TAGS, "Draft bounds");
static u16 draft_crc;

static __attribute__((noinline)) u16 edit(const Phrase *p, u8 action)
{
    Knowledge draft;
    u16 status = learning(LEARN_EDIT, p, action, &draft);
    if (!status && change) {
        draft_crc = crc16(CRC_START, &draft, sizeof(draft));
        u16 saved = bank_window(WORK_BANK);
        memcpy((void *)WORK_DRAFT, &draft, sizeof(draft));
        bank_restore(saved);
    } else if (status)
        change = CHANGE_NONE;
    return status;
}

u8 know_handle(const Phrase *p)
{
    u8 action = p->tags[0];
    view=&base;
    book.slot=0;
    if (!safe_mode && ((book.live && ((!action && p->count==1) ||
        (action==A_KNOW && p->count==2 && p->words[1][0]>='0' && p->words[1][0]<='9'))) ||
        (p->count>=3 && p->tags[2]!=S_AND &&
        (p->tags[1]==S_SYN || p->tags[1]==S_SKILL || p->tags[1]==S_FACT)))) {
        book.phrase=p;
        u16 err=module_call(MOD_BOOK,BOOK_ROUTE,&book);
        if (err) { dialog_report(err); return 1; }
        if (book.slot) view=&book.page;
        else if (!book.live) module_drop(MOD_BOOK);
    }
    if (p->count==2 && text_equal(p->words[0],"объем") && text_equal(p->words[1],"словарей")) {
        module_call(MOD_LEX_START,DICT_INFO,&dictionary);
        module_drop(MOD_LEX_START);
        ui_text("Знания, страниц "); ui_number(book.pages);
        ui_text("  Поколение "); ui_number(book.generation); ui_put('\n');
        return 1;
    }
    for (u8 i = 0; i < p->count; ++i)
        if (p->tags[i] == A_DESCRIBE) {
            ui_line("Какой тип платы? Укажите пакет драйвера.");
            ui_line("Описание можно сохранить командой факт.");
            return 1;
        }
    if (p->count == 1) {
        for (u8 i = 0; i < SKILLS; ++i) {
            if (active.skills[i].name[0] && text_equal(p->words[0], active.skills[i].name)) {
                frames[0] = (Frame){i, 0, 0};
                skill_depth = 1;
                skill_pause = 0;
                skill_budget = 24;
                skill_last = DN_OK;
                skill_fact[0] = 0;
                ui_text("Выполняю навык ");
                ui_line(active.skills[i].name);
                return 1;
            }
        }
        if (active.driver.word[0] && text_equal(p->words[0], active.driver.word)) {
            know_device();
            return 1;
        }
    }
    if (p->count >= 2 && (p->tags[1] == S_SYN || p->tags[1] == S_SKILL || p->tags[1] == S_FACT)) {
        if (action == A_LIST) action = A_KNOW;
        if (text_equal(p->words[0], "измени") || text_equal(p->words[0], "замени"))
            action = A_LEARN;
    }
    if (action == A_KNOW) {
        u16 result = learning(LEARN_REPORT, p, 0, 0);
        if (result) dialog_report(result);
        return 1;
    }
    if (action == A_DIAG) {
        know_device();
        return 1;
    }

    u8 remove_knowledge = action == A_CLEAR && p->count >= 3 &&
        (p->tags[1] == S_FACT || p->tags[1] == S_SYN || p->tags[1] == S_SKILL);
    if (!(remove_knowledge || action == A_LEARN || action == A_UNDO || action == A_INSTALL ||
          action == A_REMOVE || action == A_IMPORT || action == A_EXPORT))
        return 0;
    if (safe_mode) {
        dialog_report(DN_READ_ONLY);
        return 1;
    }
    u16 status = edit(p, action);
    if (status == DN_INVALID)
        ui_line("Уточните имя и параметры знания.");
    else if (status && status != DN_DONE)
        dialog_report(status);
    return 1;
}

u8 know_pending(void)
{
    return change != CHANGE_NONE;
}

u8 know_running(void)
{
    return skill_depth != 0;
}

u8 know_waiting(void)
{
    return skill_pause;
}

void know_abort(void)
{
    change = skill_depth = skill_pause = 0;
}

static void finish_skill(void)
{
    skill_depth = 0;
    if (session.experience_runs < 0xffff)
        ++session.experience_runs;
    session.last_result = skill_last;
    if (!skill_last && skill_fact[0])
        text_copy(session.last_fact, skill_fact, sizeof(session.last_fact));
    ui_line(skill_last ? "Навык завершён с ошибкой." : "Навык выполнен.");
    if (!safe_mode && session_save())
        ui_line("Журнал навыков не сохранён.");
}

void know_step(void)
{
    if (!skill_depth || skill_pause)
        return;
    Frame *frame = &frames[skill_depth - 1];
    const Skill *skill = &active.skills[frame->slot];
    if (frame->pc >= skill->count) {
        if (--skill_depth == 0)
            finish_skill();
        return;
    }
    if (!skill_budget--) {
        skill_last = DN_TIMEOUT;
        finish_skill();
        return;
    }
    Step step = skill->steps[frame->pc++];
    switch (step.code) {
    case SK_CALL:
        skill_last = know_dispatch(step.argument);
        if (skill_last && (frame->pc >= skill->count ||
                           skill->steps[frame->pc].code != SK_IF_ERROR_SKIP))
            finish_skill();
        break;
    case SK_IF_ERROR_SKIP:
        if (skill_last)
            frame->pc += step.argument;
        break;
    case SK_REPEAT:
        if (++frame->repeats < step.argument)
            frame->pc = 0;
        break;
    case SK_ASK:
        ui_line("Продолжить выполнение навыка? Да или нет.");
        skill_pause = 1;
        break;
    case SK_NOTE:
        text_copy(skill_fact, active.facts[step.argument].key, sizeof(skill_fact));
        ui_line(active.facts[step.argument].value);
        break;
    case SK_NEST:
        if (skill_depth == SKILLS) {
            skill_last = DN_INVALID;
            finish_skill();
        } else
            frames[skill_depth++] = (Frame){step.argument, 0, 0};
        break;
    }
}

void know_answer(u8 yes)
{
    if (skill_pause) {
        skill_pause = 0;
        if (!yes)
            skill_depth = 0;
        return;
    }
    u8 op = change;
    change = CHANGE_NONE;
    if (!yes)
        return;
    Knowledge draft;
    u16 saved = bank_window(WORK_BANK);
    memcpy(&draft, (const void *)WORK_DRAFT, sizeof(draft));
    bank_restore(saved);
    if (!op || crc16(CRC_START, &draft, sizeof(draft)) != draft_crc) {
        dialog_report(DN_CRC);
        return;
    }
    u16 status = learning(LEARN_COMMIT, 0, op, &draft);
    if (status) dialog_report(status);
}
