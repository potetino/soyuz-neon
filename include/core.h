#ifndef DN_CORE_H
#define DN_CORE_H

#include <stddef.h>
#include "console.h"

extern u16 ram_banks;
extern u32 rtc_now;
extern u8 safe_mode, disk_active;
extern volatile u16 fault_pc, stack_min, current_module;
void stack_check(void);
void stack_scan(void);
void stack_fault(void) __attribute__((noreturn));

void show_memory(void);
void resource_tests_start(void);
void ram_test_start(void);
u8 resource_tests_step(u8 key);
u8 resource_tests_active(void);
void kernel_panic(void) __attribute__((noreturn));
void editor_step(u8 key);
void editor_insert(u8 key);
void editor_forget(void);
void editor_seed(const char *last);
void editor_redraw(void);
void dialog_submit(const char *line);
void dialog_cancel(void);
void dialog_step(void);
void dialog_init(void);
void dialog_report(u16 error);
void dialog_persist(void);
const char *dialog_status(void);

void *memcpy(void *dst, const void *src, size_t n);
void *memset(void *dst, int value, size_t n);
int memcmp(const void *left, const void *right, size_t n);
u16 text_length(const char *s);
u8 text_equal(const char *a, const char *b);
void text_copy(char *dst, const char *src, u16 capacity);
u8 lower(u8 c);
u8 upper(u8 c);
u16 crc16(u16 crc, const void *data, u16 n);

#endif
