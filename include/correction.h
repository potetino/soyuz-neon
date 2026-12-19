#ifndef DN_CORRECTION_H
#define DN_CORRECTION_H

#include "language.h"
#include "dialogue.h"
#include "roles.h"

enum CorrectionOp { CORRECT_DIALOG, CORRECT_WINDOW, CORRECT_APP, RESOLVE_APP, RESET_HINT, WINDOW_HINT, RESOLVE_QUERY, REQUEST_APP };
typedef struct {
    const Phrase *phrase;
    const char *line;
    char *out;
} Correction;

/* Pass only stack/resident pointers through a UR6 remap. */
typedef struct {
    const char *text;
    u8 known, edits;
} Match;

extern char rewritten[LINE_MAX + 1];
u8 know_reserved(const char *word);
#endif
