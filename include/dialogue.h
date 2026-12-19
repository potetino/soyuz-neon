#ifndef DN_DIALOGUE_H
#define DN_DIALOGUE_H

#include "window.h"

enum PhraseOp { NORMALIZE, WARMUP, OBSERVE };
typedef struct {
    const char *input;
    char *output;
} Rewrite;

extern u8 window_app, window_utility, help_open;
void show_help(void);
#endif
