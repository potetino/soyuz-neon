#ifndef DN_MORPH_H
#define DN_MORPH_H
#include "meaning.h"
enum { MORPH_ROLE=1,MORPH_NORMAL,MORPH_SHOW };
typedef struct { const char *key; char normal[WORD_CAP]; } Morph;
#endif
