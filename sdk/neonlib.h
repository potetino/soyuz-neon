#ifndef NEON_MINILIB_H
#define NEON_MINILIB_H
/* Freestanding GNU C only. Link no hosted libc. No allocation or I/O here.
   Names follow C conventions. Include this header instead of hosted headers. */
#include <stddef.h>
#include <stdint.h>
static inline int abs(int n) { return n<0 ? -n : n; }
static inline int isdigit(int c) { return c>='0' && c<='9'; }
static inline int isspace(int c) { return c==' ' || (c>=9 && c<=13); }
static inline int toupper(int c) { return c>='a' && c<='z' ? c-32 : c; }
static inline int tolower(int c) { return c>='A' && c<='Z' ? c+32 : c; }
static inline size_t strlen(const char *s)
{
    size_t n=0;
    while (*s++) ++n;
    return n;
}
static inline int strcmp(const char *a,const char *b)
{
    while (*a && *a==*b) { ++a; ++b; }
    return (unsigned char)*a-(unsigned char)*b;
}
static inline int memcmp(const void *a,const void *b,size_t n)
{
    const unsigned char *x=a,*y=b;
    while (n--) {
        int d=*x++-*y++;
        if (d) return d;
    }
    return 0;
}
static inline void *memset(void *dst,int value,size_t n)
{
    unsigned char *p=dst;
    while (n--) *p++=(unsigned char)value;
    return dst;
}
static inline void *memcpy(void *dst,const void *src,size_t n)
{
    unsigned char *p=dst;
    const unsigned char *q=src;
    while (n--) *p++=*q++;
    return dst;
}
static inline void *memmove(void *dst,const void *src,size_t n)
{
    unsigned char *p=dst;
    const unsigned char *q=src;
    if ((uintptr_t)p <= (uintptr_t)q) return memcpy(dst,src,n);
    while (n) { --n; p[n]=q[n]; }
    return dst;
}
static inline int atoi(const char *s)
{
    while (isspace((unsigned char)*s)) ++s;
    int negative=*s=='-';
    if (negative || *s=='+') ++s;
    /* Negative accumulator also represents -32768. */
    int n=0;
    while (isdigit((unsigned char)*s)) n=n*10-(*s++-'0');
    return negative ? n : -n;
}
#endif
