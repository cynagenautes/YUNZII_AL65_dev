/* A tiny test harness: no dependencies beyond libc. */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

extern int check_failures;
extern int check_known_bugs;

#define CHECK(cond)                                                       \
    do {                                                                  \
        if (!(cond)) {                                                    \
            printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);      \
            check_failures++;                                             \
        }                                                                 \
    } while (0)

#define CHECK_EQ(a, b)                                                                                  \
    do {                                                                                                \
        long long _a = (long long)(a), _b = (long long)(b);                                             \
        if (_a != _b) {                                                                                 \
            printf("  FAIL %s:%d: %s == %s (got %lld, expected %lld)\n", __FILE__, __LINE__, #a, #b, _a, _b); \
            check_failures++;                                                                           \
        }                                                                                               \
    } while (0)

void check_bytes(const char *file, int line, const uint8_t *got, size_t got_len, const uint8_t *exp, size_t exp_len);
#define CHECK_BYTES(got, got_len, exp, exp_len) check_bytes(__FILE__, __LINE__, got, got_len, exp, exp_len)

/* A behaviour of the vendor code that is wrong but kept for now: report it,
 * do not fail. If it starts to hold, fail so the test gets updated. */
#define KNOWN_BUG(cond_when_fixed, why)                                                       \
    do {                                                                                      \
        if (cond_when_fixed) {                                                                \
            printf("  FAIL %s:%d: known bug now fixed, update the test: %s\n", __FILE__, __LINE__, why); \
            check_failures++;                                                                 \
        } else {                                                                              \
            printf("  KNOWN BUG %s:%d: %s\n", __FILE__, __LINE__, why);                       \
            check_known_bugs++;                                                               \
        }                                                                                     \
    } while (0)

#define RUN(test)                  \
    do {                           \
        printf("%s\n", #test);     \
        test();                    \
    } while (0)

int check_summary(const char *suite);
