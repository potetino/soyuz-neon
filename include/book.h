#ifndef DN_BOOK_H
#define DN_BOOK_H
#include "learning.h"
enum { BOOK_INIT=1, BOOK_ROUTE, BOOK_SAVE, BOOK_PREVIOUS, BOOK_UNDO };
typedef struct {
    Knowledge *base, *draft;
    Store *legacy;
    const Phrase *phrase;
    u16 slot, pages, generation;
    u8 live, reset;
    Knowledge page;
} Book;
extern Book book;
#endif
