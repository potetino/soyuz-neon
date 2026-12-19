#ifndef DN_MEANING_H
#define DN_MEANING_H
#include "correction.h"
#include "meaning_ids.h"

/* Request and phrase live outside UR6. Labels contain no executable data. */
typedef struct {
    const Phrase *phrase;
    u8 role[TOKEN_CAP];
} Meaning;
enum { WORD_ROLES = 1, READ_RESULT = 2, REPAIR_OBJECT = 3 };
#endif
