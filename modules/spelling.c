#include "meaning.h"
#include "repair.h"
#include "candidates.h"

/* With a budget of one edit we need only the first mismatch and the tail. */
static u8 one(const char *a, u8 n, const char *b, u8 m)
{
    while (n && m && *a == *b) {
        ++a; ++b; --n; --m;
    }
    if (!n || !m) return 1;
    if (n == m && n >= 2 && a[0] == b[1] && a[1] == b[0])
        return !memcmp(a+2, b+2, n-2);
    if (n >= m) ++a;
    if (m >= n) ++b;
    return !memcmp(a, b, (n < m ? n : m) - (n == m));
}

/* Restricted Damerau-Levenshtein (optimal string alignment).
   Three rows, only the five cells within the edit budget. */
static u8 distance(const char *a, u8 n, const char *b, u8 m)
{
    static u8 rows[3][WORD_CAP];
    u8 *older = rows[0], *last = rows[1], *now = rows[2];
    for (u8 j = 0; j <= m; ++j) last[j] = j;
    for (u8 i = 1; i <= n; ++i) {
        u8 lo = i > 2 ? i-2 : 1, hi = i+2 < m ? i+2 : m, minimum = 3;
        now[lo-1] = lo == 1 ? i : 3;
        if (hi < m) now[hi+1] = 3;
        for (u8 j = lo; j <= hi; ++j) {
            u8 d = last[j-1] + (a[i-1] != b[j-1]);
            if (last[j] < d) d = last[j]+1;
            if (now[j-1] < d) d = now[j-1]+1;
            if (i > 1 && j > 1 && a[i-1] == b[j-2] && a[i-2] == b[j-1] &&
                older[j-2] < d) d = older[j-2]+1;
            now[j] = d;
            if (d < minimum) minimum = d;
        }
        if (minimum > 2) return 3;
        u8 *swap = older; older = last; last = now; now = swap;
    }
    return last[m];
}

static u8 letters(const char *s)
{
    while (*s) {
        u8 c = *s++;
        if (!(('a' <= c && c <= 'z') || (0xa0 <= c && c <= 0xaf) ||
              (0xe0 <= c && c <= 0xef))) return 0;
    }
    return 1;
}

static u8 classify(Match *hit)
{
    const char *s = hit->text;
    u8 n = text_length(s);
    if (!n || n >= WORD_CAP) return W_UNKNOWN;
    const u8 *base = candidates;
    for (const u8 *p = base + offsets[n]; p < base + offsets[n+1]; p += n+1)
        if (!memcmp(s, p+1, n)) return *p & 127;
    if (hit->known || n < 4 || !letters(s)) return W_UNKNOWN;

    u8 best = 3, role = W_UNKNOWN;
    for (u8 m = n-2; m <= n+2 && m < WORD_CAP; ++m) {
        u8 delta = m > n ? m-n : n-m;
        u8 limit = (m > n ? m : n) >= 10 && best > 1 ? 2 : 1;
        if (delta > limit) continue;
        for (const u8 *p = base + offsets[m]; p < base + offsets[m+1]; p += m+1) {
            if (*p & 128) continue;
            const char *w = (const char *)p+1;
            u8 d;
            if (limit == 1) {
                if (!one(s,n,w,m)) continue;
                d = 1;
            } else {
                keyboard_sample();
                d = distance(s,n,w,m);
                if (d > 2) continue;
            }
            if (d < best) { best = d; role = *p; }
            else if (d == best && role != *p) role = W_AMBIGUOUS;
        }
        keyboard_sample();
    }
    if (best <= 2) hit->edits = best;
    return role;
}

/* Do not mistake an I/O error from the bank loader for a word role. */
u16 module_main(u16 op, void *arg)
{
    if (op==REPAIR_OBJECT) {
        const char *s=arg;
        u8 n=text_length(s), hit=0;
        if (n<6 || !letters(s)) return 256;
        for (u16 i=0;i<sizeof(repairs)/sizeof(*repairs);i++) {
            u8 m=repairs[i].length;
            if (n+1<m || m+1<n) continue;
            if (distance(s,n,repairs[i].word,m)!=1) continue;
            if (hit && hit!=repairs[i].role) return 256;
            hit=repairs[i].role;
        }
        return 256+hit;
    }
    return 256 + classify(arg);
}
