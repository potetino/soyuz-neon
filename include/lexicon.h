#ifndef DN_LEXICON_H
#define DN_LEXICON_H

#include "language.h"
#include "banks.h"

#define LEX_BANK (arena_bank + ARENA_LEX)
#define LEMMA_BANK (arena_bank + ARENA_LEMMA)

typedef struct {
    u8 act, topic, result;
} Rule;

typedef struct {
    u16 offset, count;
    u8 aligned;
} LexTable;

typedef struct {
    LexTable words[2];
    u16 rules_count;
    u8 rule_bytes[5 + 24 * sizeof(Rule)];
} Lexicon;

/* Both arguments are in fixed RAM. Only fixed code may switch out the
   executing module. The table is validated before its count is published. */
void lex_stage(u16 bank, u16 offset, const Block *sector, u16 bytes);
void lex_fetch(u16 bank, u16 offset, void *out, u16 bytes);

static inline u16 lemma_id(const u8 *p, u8 aligned)
{
    if (aligned)
        return *(const u16 *)p;
    return p[0] | ((u16)p[1] << 8);
}

static inline i16 form_order(const u8 *a, u8 a_len, const u8 *b, u8 b_len)
{
    u8 n = a_len < b_len ? a_len : b_len;
    while (n--) {
        u8 left = *a++, right = *b++;
        if (left == 0xf1)
            left = (u8)'е';
        if (left != right)
            return left < right ? -1 : 1;
    }
    return (i16)a_len - b_len;
}

#endif
