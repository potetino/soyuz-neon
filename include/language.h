#ifndef DN_LANGUAGE_H
#define DN_LANGUAGE_H

#include "storage.h"
#include "lex_ids.h"

#define WORD_CAP 25
#define TOKEN_CAP 16
#define NO_VOLUME 255

typedef struct {
    char words[TOKEN_CAP][WORD_CAP];
    u8 tags[TOKEN_CAP], count;
} Phrase;

typedef struct {
    char name[2][NAME_CAP];
    u8 action, volume, target_volume, ordinal, reference, filter;
    u8 unknown, conflict;
} Goal;

enum LanguageOp { LANG_PHRASE, LANG_GOAL, LANG_CONFIRM, LANG_NUMBER, LANG_REPLY, LANG_REPORT,
                  LANG_LIST, LANG_PROBE, LANG_READ_FILE, LANG_RESOURCE, LANG_GREETING, LANG_EDIT_PROMPT };
enum Report { REPORT_HELP, REPORT_STATE, REPORT_VOLUMES, REPORT_VOLUMES_CACHED,
              REPORT_TASKS, REPORT_TIME, REPORT_ATA, REPORT_RESOURCES };
enum Reply { REPLY_UNKNOWN, REPLY_YES, REPLY_NO };

typedef struct {
    const char *line;
    Phrase *phrase;
} PhraseInput;

typedef struct {
    const Phrase *phrase;
    Goal *goal;
} GoalInput;

typedef struct {
    const void *source;
    u8 answer;
} AnswerInput;

u16 lex_init(void);
u8 lex_tag(const char *word);
u8 lex_rule(u8 action, u8 topic);
u16 phrase_parse(const char *line, Phrase *out);
void goal_parse(const Phrase *phrase, Goal *out);
u8 reply_confirm(const Phrase *phrase);
u8 reply_number(const Phrase *phrase);
u8 reply_text(const char *line);

#endif
