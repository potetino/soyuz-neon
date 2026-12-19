#include "alias.h"
#include "coach.h"
#include "correction.h"
#include "knowledge.h"
#include "app_names.h"
#include "app_aliases.h"
#include "queries.h"

typedef struct {
    u8 edits, action, first, second, flexible;
    const char *miss;
} Intent;

/* Text passed to the spelling bank always lives on the stack or in the kernel. */
static u8 word(Intent *in, const char *s, u8 known)
{
    if (!known && know_reserved(s))
        known = 1;
    Match hit = {s, known, 0};
    u16 result = module_call(MOD_SPELLING, 0, &hit);
    if (result < 256) return W_UNKNOWN;
    if (hit.edits) {
        if (in->edits) return W_UNKNOWN;
        in->edits = hit.edits;
        in->miss = s;
    }
    return result - 256;
}

static const char *app_name(const Intent *in)
{
    if (!in->first) return 0;
    for (u8 i = 0; i < sizeof(patterns)/sizeof(*patterns); ++i)
        if (in->first == patterns[i].first && in->second == patterns[i].second)
            return names[patterns[i].app];
    return 0;
}

static u8 plain(u8 c)
{
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
           (c >= 0xa0 && c <= 0xaf) || (c >= 0xe0 && c <= 0xef);
}

static const char *next_word(const char *s, char *out)
{
    u8 n = 0;
    while (*s && *s != ' ') {
        u8 c = lower(*s++);
        if (!plain(c) || n == WORD_CAP-1) return 0;
        out[n++] = c;
    }
    out[n] = 0;
    while (*s == ' ') ++s;
    return n ? s : 0;
}

static u16 clarify(void)
{
    ui_role(UI_QUESTION);
    ui_line("Есть несколько вариантов. Уточните действие и объект.");
    ui_role(UI_REPLY);
    return DN_DONE;
}

/* Called only after an explicit launch missed the registry and file lookup. */
static u16 application(char *name)
{
    char a[WORD_CAP], b[WORD_CAP];
    const char *tail = next_word(name, a);
    if (!tail) return DN_UNHANDLED;
    Intent in = {0};
    in.first = word(&in, a, 0);
    if (*tail) {
        tail = next_word(tail, b);
        if (!tail || *tail || !(in.second = word(&in, b, 0))) return DN_UNHANDLED;
    }
    if (in.first == W_AMBIGUOUS || in.second == W_AMBIGUOUS) return clarify();
    const char *app = app_name(&in);
    if (!app || !in.edits) return DN_UNHANDLED;
    text_copy(name, app, LINE_MAX+1);
    return DN_OK;
}

static u16 window(Rewrite *r)
{
    if (window_active != WIN_LANGUAGE || safe_mode || tool_mode)
        return DN_UNHANDLED;
    char a[WORD_CAP], b[WORD_CAP];
    const char *tail = next_word(r->input, a);
    if (!tail) return DN_UNHANDLED;
    Intent in = {0};
    /* Never inspect the expression or the body of text/transfer commands. */
    if (*tail && window_app != MOD_CALC && window_app != MOD_FILES)
        return DN_UNHANDLED;
    u8 role = word(&in, a, 0);
    if (!role || role == W_GUARD) return DN_UNHANDLED;
    const char *cmd = 0;
    if (*tail) {
        if (window_app == MOD_CALC) {
            if (role == W_ASK && in.edits) tail = tool_arg(tail, "будет");
            else if (role != W_CALC) return DN_UNHANDLED;
            if (in.edits && tail && *tail && emit(r->output, "посчитай", tail))
                return DN_OK;
            return DN_UNHANDLED;
        }
        if (role != W_LEFT && role != W_RIGHT) return DN_UNHANDLED;
        tail = next_word(tail, b);
        if (tail && !*tail && word(&in, b, 0) == W_PANE)
            cmd = role == W_LEFT ? "левая панель" : "правая панель";
    } else if (in.edits) {
        if (role == W_HELP) {
            show_help();
            return DN_DONE;
        }
        if (window_app == MOD_ARGON || window_app == MOD_FILES) {
            if (role == W_NEXT) cmd = "дальше";
            if (role == W_PREV) cmd = "назад";
            if (role == W_UP) cmd = window_app == MOD_FILES ? "выше" : "назад";
        }
        if (window_app == MOD_ARGON && (role == W_LIST || role == W_TRACKS)) cmd = "список";
        if (window_app == MOD_A2PICO && role == W_DISKETTES) cmd = "дискеты";
    }
    if (!cmd || !in.edits) return DN_UNHANDLED;
    text_copy(r->output, cmd, LINE_MAX+1);
    return DN_OK;
}

static const char *query(u8 role)
{
    switch (role) {
    case W_APPS: return "выведи программы";
    case W_DOCS: return "покажи мои документы";
    case W_AUDIO: return "покажи музыку";
    case W_IMAGES: return "покажи изображения";
    case W_DOWNLOAD: return "покажи загрузки";
    case W_MEM: return "память";
    case W_TASK: return "задачи";
    case W_DEV: return "устройства";
    case W_TIME: return "время";
    case W_STATUS: return "состояние";
    case W_DISKS: return "носители";
    case W_SELF: return "представься";
    case W_HELP: return "помощь";
    }
    return 0;
}

static char prior[WORD_CAP];

/* Offer the existing explicit two-step teaching path, never write the dictionary here. */
static void hint(const char *miss, const char *target)
{
    if (text_length(miss) >= KNOW_NAME) return;
    if (text_equal(miss, prior)) {
        ui_line("Сохранить это слово? Для обучения введите");
        ui_text("Запомни синоним ");
        ui_text(miss);
        ui_text(" для ");
        ui_line(target);
        prior[0] = 0;
    } else text_copy(prior, miss, sizeof(prior));
}

static u16 dialog(Correction *r)
{
    const Phrase *p = r->phrase;
    if (p->count == 2 && text_equal(p->words[0], "об") &&
        text_equal(p->words[1], "авторе")) {
        ui_line("автор Александр Ермаков (potetino@gmail.com)");
        return DN_DONE;
    }
    if (!p->tags[0] && know_reserved(p->words[0])) return DN_UNHANDLED;
    Intent in = {0};
    /* Isolate the literal argument before considering any spelling candidates. */
    if (p->count >= 2 && text_equal(p->words[1], "файл")) {
        if (p->tags[0] || p->count != 3 || word(&in, p->words[0], 0) != W_FIND || !in.edits)
            return DN_UNHANDLED;
        const char *s = r->line;
        while (*s && *s != ' ') ++s;
        while (*s == ' ') ++s;
        const char *tail = tool_arg(s, "файл");
        if (!tail || !*tail) return DN_UNHANDLED;
        char literal[LINE_MAX+1];
        text_copy(literal, tail, sizeof(literal));
        return emit(r->out, "найди файл", literal) ? DN_OK : DN_UNHANDLED;
    }
    for (const char *s = r->line; *s; ++s)
        if (*s != ' ' && *s != ',' && *s != '?' && *s != '!' && !plain(lower(*s)))
            return DN_UNHANDLED;
    u8 label = 0;
    for (u8 i = 0; i < p->count; ++i) {
        u8 role = word(&in, p->words[i], p->tags[i]);
        if (!role || role == W_GUARD) return DN_UNHANDLED;
        if (role == W_AMBIGUOUS) return clarify();
        if (role == W_POLITE) { in.flexible = 1; continue; }
        if (role == W_ALL || role == W_MY) continue;
        if (role == W_LABEL && !in.first && !label) { label = 1; continue; }
        if (role == W_LIST || role == W_ASK) role = W_SHOW;
        if (role >= W_RUN && role <= W_FIND) {
            if (in.action && (role != W_SHOW || in.action != W_SHOW))
                return DN_UNHANDLED;
            in.action = role;
            if (i) in.flexible = 1;
        } else if (!in.first) in.first = role;
        else if (!in.second) in.second = role;
        else return DN_UNHANDLED;
    }
    if (!in.edits && !in.flexible) return DN_UNHANDLED;
    if (in.action == W_RUN || in.action == W_OPEN) {
        const char *name = app_name(&in);
        if (name && emit(r->out, "запусти программу", name)) return DN_OK;
    }
    if (label || in.action == W_RUN || in.action == W_FIND || in.second) return DN_UNHANDLED;
    const char *cmd = query(in.first);
    if (!cmd) return DN_UNHANDLED;
    if (in.first == W_HELP) {
        show_help();
        return DN_DONE;
    }
    if (p->count == 1 && in.miss && in.first >= W_MEM && in.first <= W_SELF)
        hint(in.miss, cmd);
    text_copy(r->out, cmd, LINE_MAX+1);
    return DN_OK;
}

/* Only leave an application for an explicit system request. Literal program
   input has already been offered to its owner before this fallback runs. */
u16 module_main(u16 op, void *arg)
{
    if (op == RESET_HINT) {
        prior[0] = 0;
        return DN_OK;
    }
    if (op == RESOLVE_QUERY) {
        /* Optional introductions are only valid on read-only questions. */
        Rewrite *r = arg;
        const char *s = r->input;
        /* Group handling rechecks the original operator line, without
           fuzzy matching, before it can even ask for a restart. */
        if (phrase_matches(s,REBOOT_FORMS,0)) return DN_GROUP;
        if (REWRITE(query, s, r->output)) return DN_OK;
        /* Match the whole normalized question, never a program name or file argument. */
        const char *version = tool_arg(s, "какая");
        if (phrase_matches(version ? version : s,
                "версия\0версия системы\0версия операционной системы\0версия ос\0", 0)) {
            ui_line("Версия ОС СОЮЗ НЕОН 1.0 (тестовая сборка от 15.12.2026 года).");
            return DN_DONE;
        }
        if (tool_word(s,"что за приложения тут работают") || tool_word(s,"какие программы тут работают") ||
            tool_word(s,"какие приложения сейчас работают")) {
            text_copy(r->output,"задачи",LINE_MAX+1);return DN_OK;
        }
        const char *q = tool_arg(s, "скажи");
        if (!q) q = tool_arg(s, "покажи");
        if (!q) q = tool_arg(s, "подскажи");
        if (!q) q = tool_arg(s, "посмотреть");
        return q && *q && REWRITE(query, q, r->output) ? DN_OK : DN_UNHANDLED;
    }
    if (op == REQUEST_APP) {
        Rewrite *r=arg;
        const char *name=tool_arg(r->input,"плату");
        if (!name) name=r->input;
        if (REWRITE(app,name,r->output)) return DN_OK;
        /* A single transposition or insertion in one explicitly requested
           built-in name. Never complete paths, user words or arguments. */
        char token[WORD_CAP];
        const char *tail=next_word(name,token);
        if (!tail || *tail || know_reserved(token)) return DN_UNHANDLED;
        Intent intent={0};
        intent.first=word(&intent,token,0);
        const char *app=app_name(&intent);
        if (!app || intent.edits!=1) return DN_UNHANDLED;
        text_copy(r->output,app,LINE_MAX+1);
        return DN_OK;
    }
    if (op == RESOLVE_APP) {
        Rewrite *r = arg;
        return REWRITE(app, r->input, r->output) ? DN_OK : DN_UNHANDLED;
    }
    if (op == CORRECT_WINDOW) return window(arg);
    if (op == CORRECT_APP) return application(arg);
    return dialog(arg);
}
