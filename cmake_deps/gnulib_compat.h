#pragma once

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#ifndef _XOPEN_SOURCE
#define _XOPEN_SOURCE 700
#endif

#include <wchar.h>
#include <wctype.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <uchar.h>

/* Enkla sträng- och minnesmakron från Gnulib */
#define streq(a, b) (strcmp((a), (b)) == 0)
#define memeq(a, b, n) (memcmp((a), (b), (n)) == 0)
#define strnul(s) ((s) + strlen(s))
#define gl_va_copy(a, b) va_copy((a), (b))
#define mbszero(ps) memset((ps), 0, sizeof(mbstate_t))

/* Mappa Gnulibs c32-funktioner till Linux/glibc standard wchar/uchar */
#define btoc32(c) ((wint_t)btowc(c))
#define c32rtomb(s, wc, ps) wcrtomb((s), (wchar_t)(wc), (ps))
#define mbrtoc32(pwc, s, n, ps) mbrtowc((wchar_t *)(pwc), (s), (n), (ps))
#define c32width(wc) wcwidth((wchar_t)(wc))
#define c32isalnum(wc) iswalnum((wint_t)(wc))
#define c32isalpha(wc) iswalpha((wint_t)(wc))
#define c32isblank(wc) iswblank((wint_t)(wc))
#define c32iscntrl(wc) iswcntrl((wint_t)(wc))
#define c32isdigit(wc) iswdigit((wint_t)(wc))
#define c32isgraph(wc) iswgraph((wint_t)(wc))
#define c32islower(wc) iswlower((wint_t)(wc))
#define c32isprint(wc) iswprint((wint_t)(wc))
#define c32ispunct(wc) iswpunct((wint_t)(wc))
#define c32isspace(wc) iswspace((wint_t)(wc))
#define c32isupper(wc) iswupper((wint_t)(wc))
#define c32isxdigit(wc) iswxdigit((wint_t)(wc))
#define c32tolower(wc) towlower((wint_t)(wc))
#define c32toupper(wc) towupper((wint_t)(wc))

/* Gnulib mbsnlen (count multibyte-chars max n bytes) */
static inline size_t mbsnlen(const char *string, size_t len) {
    mbstate_t state;
    memset(&state, 0, sizeof(state));
    size_t count = 0;
    size_t pos = 0;
    while (pos < len && string[pos] != '\0') {
        size_t bytes = mbrtowc(NULL, string + pos, len - pos, &state);
        if (bytes == (size_t)-1 || bytes == (size_t)-2) {
            pos++;
            memset(&state, 0, sizeof(state));
        } else if (bytes == 0) {
            break;
        } else {
            pos += bytes;
        }
        count++;
    }
    return count;
}
