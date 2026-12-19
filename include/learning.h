#ifndef DN_LEARNING_H
#define DN_LEARNING_H

#include "knowledge.h"

#define ALIASES 7
#define FACTS 3
#define SKILLS 4
#define FACT_VALUE 30
#define KNOW_FILE "KNOW.DNK"

enum Change { CHANGE_NONE, CHANGE_KNOW, CHANGE_DRIVER, CHANGE_EXPORT, CHANGE_RESET, CHANGE_UNDO };
enum SkillOp { SK_CALL = 1, SK_IF_ERROR_SKIP, SK_REPEAT, SK_ASK, SK_NOTE, SK_NEST };

typedef struct { char word[KNOW_NAME]; u8 action, revision; } KnowledgeAlias;
typedef struct { char key[KNOW_NAME], value[FACT_VALUE]; u8 revision, source; } Fact;
typedef struct { u8 code, argument; } Step;
typedef struct { char name[KNOW_NAME]; u8 count, revision; Step steps[SKILL_STEPS]; } Skill;
typedef struct { u8 slot, pc, repeats; } Frame;

/* Keep the previous disk format readable, including both rollback slots. */
typedef struct {
    u16 version, revision;
    KnowledgeAlias aliases[4];
    Fact facts[3];
    Skill skills[3];
    DriverPackage driver;
} LegacyKnowledge;

typedef struct {
    u16 version, revision;
    KnowledgeAlias aliases[ALIASES];
    Fact facts[FACTS];
    Skill skills[SKILLS];
    DriverPackage driver;
} Knowledge;

typedef struct {
    u16 magic[2], version, bytes;
    Knowledge body;
    u16 crc;
} Export;

_Static_assert(sizeof(LegacyKnowledge) == 410, "Original knowledge format");
_Static_assert(sizeof(Knowledge) == 498, "Knowledge v2 fits the 500-byte payload");
_Static_assert(sizeof(Export) <= SECTOR_BYTES, "Export fits one file sector");
void know_upgrade(Knowledge *out, const LegacyKnowledge *old);

static inline u8 safe_action(u8 action)
{
    return action && action <= A_VOLUMES;
}

enum LearningOp { LEARN_REPORT, LEARN_ADD, LEARN_FORGET, LEARN_VALIDATE, LEARN_EDIT, LEARN_COMMIT };

/* Both records and the parsed phrase live outside the switchable UR6 bank.
   Only know_answer() can commit a draft, after the user confirms it. */
typedef struct {
    Knowledge *current;
    Knowledge *pending;
    const Phrase *phrase;
    Store *store;
    u8 action;
} LearningRequest;

u8 know_reserved(const char *word);
void know_ask(u8 operation, const char *label, const char *name);
#endif
