#include "alias.h"
#include "coach.h"
#include "personal.h"
#include "app_registry.h"
#include "correction.h"
#include "intents.h"

static const char *skip(const char *s, const char *prefixes)
{
    while (*prefixes) {
        const char *tail = tool_arg(s, prefixes);
        prefixes += text_length(prefixes) + 1;
        if (tail && *tail)
            return tail;
    }
    return s;
}

static u16 normalize(Rewrite *r)
{
    static const char introductions[] =
        "мне бы глянуть\0мне нужны\0ну и\0мне нужен\0мне нужна\0мне нужно\0пожалуйста\0неон\0плиз\0можешь\0можно\0будь добр\0"
        "будь добра\0я хочу\0хочу\0давай\0please\0could you\0";
    static const char manual[] =
        "отдай управление\0передай управление\0дай управление\0возьми под управление\0"
        "управлять\0ручное управление\0control\0";
    static const char launch[] =
        "запусти\0запустим\0запустить\0запускай\0запустите\0запсти\0открой\0открыть\0"
        "откройте\0откроем\0открои\0покажи\0включи\0вызови\0выполни\0старт\0"
        "поиграем в\0сыграем в\0run\0launch\0start\0open\0";
    static const char labels[] =
        "программу\0программой\0приложение\0приложением\0игру\0игрой\0"
        "плату\0утилиту\0прогу\0program\0app\0game\0мне\0";
    char clean[LINE_MAX + 1], app[LINE_MAX + 1];
    const char *src = r->input;
    if (group_candidate(src)) return DN_GROUP;
    u8 n = 0;
    for (; *src; ++src) {
        if (*src == ' ' || *src == ',') {
            if (n && clean[n - 1] != ' ')
                clean[n++] = ' ';
        } else {
            clean[n++] = *src;
        }
    }
    while (n && (clean[n-1] == ' ' || clean[n-1] == '!' || clean[n-1] == '?' || clean[n-1] == '.'))
        --n;
    clean[n] = 0;
    const char *s = clean;
    for (u8 i = 0; i < 3; ++i)
        s = skip(s, introductions);
    for (char *part = clean; *part; ++part) {
        if (*part == ' ' && part > s && (tool_word(part+1, "пожалуйста") ||
            tool_word(part+1, "неон") || tool_word(part+1, "please")))
            *part = 0;
    }
    /* Resolve a known program before interpreting "открой мне X" as a path. */
    const char *requested = tool_arg(s, "открой мне");
    if (!requested && tool_arg(clean,"мне нужен")) requested=s;
    if (requested && *requested) {
        Rewrite match = {requested, app};
        if (module_call(MOD_UNDERSTAND, REQUEST_APP, &match) == DN_OK &&
            emit(r->output, "запусти программу", app)) return DN_OK;
    }
    if (REWRITE(main, s, r->output))
        return DN_OK;
    Rewrite request = {s, r->output};
    u16 query = module_call(MOD_UNDERSTAND, RESOLVE_QUERY, &request);
    if (query != DN_UNHANDLED) return query;
    const char *target = skip(s, manual);
    u8 handoff = target != s;
    if (!handoff)
        target = skip(s, launch);
    const char *name = skip(target, labels);
    /* Bare names that already enter the line-oriented tools retain that meaning. */
    if (target == s && s == clean && (tool_word(s, "файлы") || tool_word(s, "блокнот") ||
                        tool_word(s, "тур") || tool_word(s, "презентация")))
        return DN_UNHANDLED;
    /* name points inside clean. Both strings must survive a bank switch. */
    Rewrite match = {name, app};
    u16 result = module_call(MOD_UNDERSTAND, RESOLVE_APP, &match);
    if (result != DN_OK && result != DN_UNHANDLED) return result;
    /* Explicit launch verbs may also target a newly installed local app.
       A bare, unrelated utterance never launches a package. */
    if (result == DN_UNHANDLED && !handoff && target != s && name==target &&
        (tool_arg(s,"запусти") || tool_arg(s,"run") || tool_arg(s,"launch"))) {
        RegistryLaunch entry = {.name=name};
        u16 reg=module_call(MOD_REGISTRY,REG_FIND,&entry);
        if (!reg && (entry.target==REG_LOCAL ||
             (entry.target==REG_LEGACY && entry.file.file.parent)) &&
             emit(r->output,"запусти программу",name)) return DN_OK;
    }
    if (result == DN_OK) {
        if (emit(r->output, handoff ? "передай управление программой" : "запусти программу", app))
            return DN_OK;
    }
    if (s != clean) {
        text_copy(r->output, s, LINE_MAX + 1);
        return DN_OK;
    }
    return DN_UNHANDLED;
}

u16 module_main(u16 op, void *arg)
{
    /* Read both dictionaries before the first interactive command. */
    if (op==OBSERVE) {
        for (u8 i=0;i<5;i++) recent[i]=recent[i+1];
        recent[5]=*(u8 *)arg;
        suggested=recent[5]!=recent[4] && recent[2]==recent[4] && recent[3]==recent[5]?2:0;
        if (!suggested && recent[0]==recent[3] && recent[1]==recent[4] &&
            recent[2]==recent[5] && (recent[3]!=recent[4] || recent[4]!=recent[5])) suggested=3;
        if (suggested)
            ui_line(suggested==2?"Сохранить пару? Научи порядку распорядок":"Сохранить тройку? Научи порядку распорядок");
        return DN_OK;
    }
    if (op == WARMUP) {
        u16 rc=module_call(MOD_UNDERSTAND, RESET_HINT, 0);
        if (!rc && !safe_mode) {
            if (module_call(MOD_RULES,RULE_BOOT,0)) ui_line("Автозапуск пропущен.");
            module_drop(MOD_RULES);
            module_call(MOD_ASSIST,PERSON_BOOT,0);
            module_drop(MOD_PLAN);
        }
        return rc;
    }
    if (op == NORMALIZE)
        return normalize(arg);
    return DN_UNHANDLED;
}
