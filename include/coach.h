#ifndef DN_COACH_H
#define DN_COACH_H
#include "core.h"
enum { COACH_REFERENCE=1, COACH_LEARN, COACH_UNKNOWN, COACH_HINT, COACH_STEP, COACH_PAIR, PLAN_CLOCK, PLAN_ROUTE, RULE_CHECK, RULE_RUN, RULE_BOOT, PLAN_ABORT, PLAN_TEACH=257 };
extern u8 guide_topic;
extern u8 coaching, recent[6], suggested;
extern u8 plan_size, plan_steps[8];
#define GOAL_WORDS "цель\0цели\0исправь цель\0откати цель\0заметка\0вспомни заметку\0"

const char *phrase_matches(const char *line,const char *list,u8 prefix);
#endif
