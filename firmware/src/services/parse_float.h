#pragma once

#include <stdbool.h>
#include <stdint.h>

/* strtof() for settings and commands: the C library's brings malloc and
 * 2 KB of RAM with it. *end is the first unconverted character (the text's
 * start: no number); "inf" and "nan" are none. */
static inline float tiles_parse_float(const char *text, char **end) {
    const char *p = text;
    while (*p == ' ' || *p == '\t') {
        p++;
    }
    bool minus = *p == '-';
    p += *p == '-' || *p == '+' ? 1 : 0;
    uint64_t digits = 0u;
    int32_t tens = 0;
    bool point = false, any = false;
    for (; (*p >= '0' && *p <= '9') || (*p == '.' && !point); p++) {
        if (*p == '.') {
            point = true;
            continue;
        }
        any = true;
        if (digits < 100000000000000000u) {
            digits = digits * 10u + (uint64_t)(*p - '0');
            tens -= point ? 1 : 0;
        } else {
            tens += point ? 0 : 1; /* past a float's precision */
        }
    }
    if (!any) {
        *end = (char *)text;
        return 0.0f;
    }
    if (*p == 'e' || *p == 'E') {
        const char *q = p + 1;
        bool down = *q == '-';
        q += *q == '-' || *q == '+' ? 1 : 0;
        if (*q >= '0' && *q <= '9') {
            int32_t e = 0;
            for (; *q >= '0' && *q <= '9'; q++) {
                e = e < 1000 ? e * 10 + (*q - '0') : e;
            }
            tens += down ? -e : e;
            p = q;
        }
    }
    *end = (char *)p;
    double v = (double)digits, ten = 10.0;
    bool divide = tens < 0;
    uint32_t left = (uint32_t)(divide ? -tens : tens);
    for (left = left < 100u ? left : 100u; left != 0u; left >>= 1) {
        if ((left & 1u) != 0u) {
            v = divide ? v / ten : v * ten;
        }
        ten *= ten;
    }
    return (float)(minus ? -v : v);
}
