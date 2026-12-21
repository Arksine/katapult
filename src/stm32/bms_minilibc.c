// Small memcpy/memmove/memset/memcmp for the Nomadic BMS Katapult build.
// The newlib-nano shipped with Ubuntu's arm-none-eabi 13.2 is built for speed
// (memcpy alone is 308 bytes); with the BMS board code the bootloader would no
// longer fit below the flash-flag page at 0x08001800. These byte loops are what
// the original 2026-12-01 build linked in (memcpy 28 bytes).

#include <stddef.h>

#define MINILIBC __attribute__((used, externally_visible, \
                                optimize("no-tree-loop-distribute-patterns")))

MINILIBC void *
memcpy(void *dst, const void *src, size_t n)
{
    unsigned char *d = dst;
    const unsigned char *s = src;
    while (n--)
        *d++ = *s++;
    return dst;
}

MINILIBC void *
memmove(void *dst, const void *src, size_t n)
{
    unsigned char *d = dst;
    const unsigned char *s = src;
    if (d < s) {
        while (n--)
            *d++ = *s++;
    } else {
        while (n--)
            d[n] = s[n];
    }
    return dst;
}

MINILIBC void *
memset(void *dst, int c, size_t n)
{
    unsigned char *d = dst;
    while (n--)
        *d++ = (unsigned char)c;
    return dst;
}

MINILIBC int
memcmp(const void *a, const void *b, size_t n)
{
    const unsigned char *p = a, *q = b;
    for (; n; n--, p++, q++)
        if (*p != *q)
            return *p - *q;
    return 0;
}
