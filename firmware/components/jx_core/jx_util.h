#pragma once
#include <string.h>
// Bounded string copy that always terminates (and never trips -Wstringop-truncation).
static inline void jx_cpy(char *d, size_t cap, const char *s)
{
    if (!cap) return;
    size_t n = s ? strlen(s) : 0;
    if (n >= cap) n = cap - 1;
    if (n) memcpy(d, s, n);
    d[n] = 0;
}
