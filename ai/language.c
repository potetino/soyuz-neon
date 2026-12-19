#include "lexicon.h"
#include "module.h"
#include "wordbank.h"
WordBank dictionary;

static Lexicon lex;

void lex_stage(u16 bank, u16 offset, const Block *sector, u16 bytes)
{
    u16 previous = bank_window(bank);
    memcpy((void *)(APERTURE + offset), sector, bytes);
    bank_restore(previous);
}

void lex_fetch(u16 bank, u16 offset, void *out, u16 bytes)
{
    u16 previous = bank_window(bank);
    memcpy(out, (const void *)(APERTURE + offset), bytes);
    bank_restore(previous);
}

u16 lex_init(void)
{
    memset(&lex, 0, sizeof(lex));
    u16 error = module_call(MOD_LEX_START, 0, &lex);
    if (!error) error=module_call(MOD_LEX_START,DICT_BOOT,&dictionary);
    module_drop(MOD_LEX_START);
    if (error)
        memset(&lex, 0, sizeof(lex));
    return error;
}

static u8 lemma_tag(u16 index)
{
    bank_select(LEMMA_BANK);
    const u16 *offsets = (const u16 *)APERTURE + 4;
    const u8 *lemma = (const u8 *)APERTURE + offsets[index];
    return lemma[0];
}

static u8 base_tag(const char *word)
{
    static const struct { const char *word; u8 tag; } basic[] = {
        {"помощь", A_HELP}, {"help", A_HELP}, {"кто", A_SELF}, {"ты", S_IGNORE},
        {"состояние", A_STATUS}, {"память", A_MEMORY}, {"памяти", A_MEMORY},
        {"сколько", S_IGNORE}, {"время", A_TIME}, {"отмена", A_CANCEL},
        {"нет", A_NO}, {"да", A_YES}, {"диски", A_VOLUMES}, {"задачи", A_TASKS},
        {"очисти", A_CLEAR}, {"историю", S_HISTORY}, {"сеанс", S_SESSION}
    };
    for (u8 i = 0; i < sizeof(basic) / sizeof(basic[0]); ++i)
        if (text_equal(word, basic[i].word))
            return basic[i].tag;
    return 0;
}

static u8 lookup(const char *word, u8 length, const LexTable *table, u16 bank)
{
    u16 previous = bank_window(bank);
    const u8 *start = (const void *)(APERTURE + table->offset);
    const u16 *offsets = (const u16 *)start + 4;
    u16 lo = 0, hi = table->count;
    u8 tag = 0;
    while (lo < hi) {
        u16 mid = lo + (hi - lo) / 2;
        const u8 *entry = start + offsets[mid];
        i16 cmp = form_order((const u8 *)word, length, entry + 3, entry[2]);
        if (!cmp) {
            tag = lemma_tag(lemma_id(entry, table->aligned));
            break;
        }
        if (cmp < 0)
            hi = mid;
        else
            lo = mid + 1;
    }
    bank_restore(previous);
    return tag;
}

u8 lex_tag(const char *word)
{
    if (!lex.words[0].count)
        return base_tag(word);
    u8 length = text_length(word);
    /* Older primary volumes can still carry the former name as a filler word. */
    if (length == 6 && !memcmp(word, "neodia", 6))
        return 0;
    u8 tag = lookup(word, length, &lex.words[0], LEX_BANK);
    return tag || !lex.words[1].count ? tag : lookup(word, length, &lex.words[1], LEMMA_BANK);
}

u8 lex_rule(u8 action, u8 topic)
{
    const Rule *rules = (const void *)(lex.rule_bytes + 5);
    for (u16 i = 0; i < lex.rules_count; ++i)
        if (rules[i].act == action && rules[i].topic == topic)
            return rules[i].result;
    return action;
}

u16 phrase_parse(const char *line, Phrase *out)
{
    PhraseInput request = {line, out};
    return module_call(MOD_LANGUAGE, LANG_PHRASE, &request);
}

void goal_parse(const Phrase *p, Goal *g)
{
    GoalInput request = {p, g};
    if (module_call(MOD_LANGUAGE, LANG_GOAL, &request)) {
        memset(g, 0, sizeof(*g));
        g->conflict = 1;
    }
}

static u8 answer(u16 op, const void *source, u8 missing)
{
    AnswerInput request = {source, missing};
    return module_call(MOD_LANGUAGE, op, &request) ? missing : request.answer;
}

u8 reply_confirm(const Phrase *p)
{
    return answer(LANG_CONFIRM, p, REPLY_UNKNOWN);
}

u8 reply_number(const Phrase *p)
{
    return answer(LANG_NUMBER, p, 255);
}

u8 reply_text(const char *line)
{
    return answer(LANG_REPLY, line, REPLY_UNKNOWN);
}
