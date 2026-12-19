#ifndef DN_RUNTIME_H
#define DN_RUNTIME_H

#include "storage.h"

#define RESULT_LIMIT 8
#define HISTORY_CAP 64

typedef struct {
    u8 volume, count, selected, reserved;
    FileRef results[RESULT_LIMIT];
    char history[HISTORY_CAP];
    u16 experience_runs, last_result;
    char last_fact[16];
} Session;

typedef struct {
    u16 base, magic, generation;
    u8 active, loaded;
} Store;

extern Session session;

u16 store_load(Store *store, void *out, u16 size);
u16 store_save(Store *store, const void *in, u16 size);
u16 store_previous(const Store *store, void *out, u16 size);
u16 session_load(void);
u16 session_save(void);
u16 session_reset(void);

u16 app_start(const FileRef *file);
u16 app_payload(const char *name, const void *bytes, u16 length);
u16 app_step(void);
u8 app_active(void);
u8 app_waiting(void);
u8 app_question(char *out, u16 capacity);
u16 app_bytes(void);
extern FileRef running_app;
u16 dialog_exec(const FileRef *file);
u16 app_answer(u8 answer);
void app_cancel(void);

#endif
