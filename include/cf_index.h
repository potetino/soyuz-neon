#ifndef DN_CF_INDEX_H
#define DN_CF_INDEX_H
#include "neon.h"
#define CF_UNKNOWN 0xffff
#define CF_DELETED 0xfffe
void cf_reset(void);
void cf_remember(u16 id,u16 parent,const char *name);
u16 cf_candidate(u16 id,u16 last,u16 parent,const char *name,u16 *vacant);
#endif
