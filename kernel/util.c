#include "core.h"

int memcmp(const void *left, const void *right, size_t n)
{
    const u8 *a = left, *b = right;
    while (n--) {
        int diff = *a++ - *b++;
        if (diff)
            return diff;
    }
    return 0;
}

u16 text_length(const char *s)
{
    const char *end = s;
    while (*end)
        ++end;
    return end - s;
}

u8 text_equal(const char *a, const char *b)
{
    while (*a && *a == *b) {
        ++a;
        ++b;
    }
    return *a == *b;
}

void text_copy(char *dst, const char *src, u16 capacity)
{
    while (--capacity && *src)
        *dst++ = *src++;
    *dst = 0;
}

u8 lower(u8 c)
{
    if (c >= 'A' && c <= 'Z')
        return c + 32;
    if (c >= 0x80 && c <= 0x8f)
        return c + 0x20;
    if (c >= 0x90 && c <= 0x9f)
        return c + 0x50;
    if (c == 0xf0 || c == 0xf1)
        return 'е';
    return c;
}

u8 upper(u8 c)
{
    if (c >= 'a' && c <= 'z')
        return c - 32;
    if (c >= 0xa0 && c <= 0xaf)
        return c - 0x20;
    if (c >= 0xe0 && c <= 0xef)
        return c - 0x50;
    if (c == 0xf1)
        return 0xf0;
    return c;
}

#include "crc_table.h"
