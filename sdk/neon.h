#ifndef NEON_C_API_H
#define NEON_C_API_H
/* NEON C 2.0. All integer arguments and results are signed 16-bit words. */
void neon_print(const char *s);  /* CP866, no implicit newline, up to 96 bytes */
void neon_number(int n);        /* decimal number followed by LF */
void neon_bar(int count);       /* 0..60 '#' characters followed by LF */
void neon_note(int key);        /* built-in sound: 1..8, 0 stops */
void neon_sleep(int seconds);   /* 0..60, cooperative */
void neon_yield(void);
int neon_ram(void);             /* KiB */
int neon_free(void);            /* free arena banks converted to KiB */
int neon_version(void);         /* DN_RELEASE_CODE */
int neon_tasks(void);           /* running native programs */
int neon_slots(void);           /* high-water count of DNFS directory slots */
int neon_ticks(void);           /* quarter seconds modulo 32768 */
/* 1.1. For all operations below a value below -1 means an OS error.
   Set graphics mode before using the drawing and input functions. */
int neon_screen(int mode); /* 1 = 416x150, 2 = 416x300, 0 = release */
int neon_clear(int color);
int neon_pixel(int x, int y, int color);
int neon_line(int x, int y, int x2, int y2, int color);
int neon_rect(int x, int y, int width, int height, int color);
int neon_text(int x, int y, int color, const char *text);
int neon_key(void);       /* last pending key, 0 when idle */
int neon_cursor(int color); /* optional crosshair 0..15, -1 hides */
int neon_mouse(void);     /* sample position, return buttons: left 1, right 2 */
int neon_mx(void);        /* last sampled X */
int neon_my(void);        /* last sampled Y */
int neon_open(const char *path, int mode); /* relative to USER, 0 read, 1 new, 2 append */
int neon_getc(void);      /* 0..255 or -1 at EOF */
int neon_putc(int byte);
int neon_puts(const char *s);
int neon_size(void);
int neon_seek(int position);
int neon_close(void);     /* publish complete file, release handle */
int neon_abort(void);     /* discard buffered changes */
/* 2.0, DNEX ABI 1. Timed sound is asynchronous. */
int neon_tone(int hz, int quarters);  /* 40..5000, 1..240; (0,0) stops */
int neon_palette(int index,int r,int g,int b);
int neon_window(const char *title);   /* current graphics surface */
int neon_button(int id,const char *caption); /* 1..3 from left to right */
int neon_event(void); /* activated button id, zero when idle */
int neon_sprite(int x,int y,int color,const char *hexrows);
int neon_buffer(int action); /* 1 allocate back page, 2 swap, 0 release back page */
int neon_banks(int pages);
int neon_peek(int page,int offset);
int neon_poke(int page,int offset,int byte);
int neon_entry(const char *path,int device,int after);
int neon_name(int index);
int neon_stream(const char *path,int device,int pages);
int neon_pull(int page,int offset);
int neon_push(int page,int offset,int bytes);
int neon_end(int commit);
int neon_hide(void);
int neon_restore(void);
int neon_focus(void);
int neon_menu(int id,const char *caption);
int neon_music(const char *file);
int neon_psg(int reg,int value);
int neon_send(const char *line);
int neon_recv(int index);
int neon_link(void);
#endif
