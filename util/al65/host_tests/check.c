#include <stdint.h>

#include "check.h"

int check_failures;
int check_known_bugs;

void check_bytes(const char *file, int line, const uint8_t *got, size_t got_len, const uint8_t *exp, size_t exp_len) {
    if (got_len == exp_len && memcmp(got, exp, exp_len) == 0) return;
    printf("  FAIL %s:%d: bytes differ (got %zu, expected %zu)\n", file, line, got_len, exp_len);
    printf("    got:     ");
    for (size_t i = 0; i < got_len; i++) printf("%02X ", got[i]);
    printf("\n    expected:");
    for (size_t i = 0; i < exp_len; i++) printf(" %02X", exp[i]);
    printf("\n");
    check_failures++;
}

int check_summary(const char *suite) {
    printf("%s: %s (%d failure(s), %d known bug(s))\n", suite, check_failures ? "FAILED" : "OK", check_failures, check_known_bugs);
    return check_failures ? 1 : 0;
}
