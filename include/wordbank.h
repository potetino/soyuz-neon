#ifndef DN_WORDBANK_H
#define DN_WORDBANK_H
#include "banks.h"
#include "volume2.h"

enum { DICT_BOOT=1, DICT_FIND, DICT_RELEASE, DICT_INFO };
typedef struct {
    BankRef cache;
    u16 id, serial, crc, pages, loaded, hot;
} Layer;
typedef struct {
    Layer layers[2];
    u16 hits, reads;
    const char *key;
    u8 action;
} WordBank;
extern WordBank dictionary;
#endif
