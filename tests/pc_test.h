#ifndef PC_TEST_H
#define PC_TEST_H

#include <math.h>
#include <stdio.h>

static int pc_checks = 0;
static int pc_failures = 0;

#define CHECK(cond)                                                        \
    do {                                                                   \
        pc_checks++;                                                       \
        if (!(cond)) {                                                     \
            pc_failures++;                                                 \
            fprintf(stderr, "FAIL %s:%d: CHECK(%s)\n", __FILE__, __LINE__, \
                    #cond);                                                \
        }                                                                  \
    } while (0)

#define CHECK_EQ_I64(a, b)                                                              \
    do {                                                                                \
        pc_checks++;                                                                    \
        long long _a = (long long)(a);                                                  \
        long long _b = (long long)(b);                                                  \
        if (_a != _b) {                                                                 \
            pc_failures++;                                                              \
            fprintf(stderr, "FAIL %s:%d: %s=%lld expected %s=%lld\n", __FILE__,         \
                    __LINE__, #a, _a, #b, _b);                                          \
        }                                                                               \
    } while (0)

#define CHECK_NEAR(a, b, eps)                                                           \
    do {                                                                                \
        pc_checks++;                                                                    \
        double _a = (double)(a);                                                        \
        double _b = (double)(b);                                                        \
        if (!(fabs(_a - _b) <= (eps))) {                                                \
            pc_failures++;                                                              \
            fprintf(stderr, "FAIL %s:%d: %s=%f expected %s=%f (+-%f)\n", __FILE__,      \
                    __LINE__, #a, _a, #b, _b, (double)(eps));                           \
        }                                                                               \
    } while (0)

static int pc_report(const char *suite)
{
    if (pc_failures != 0) {
        fprintf(stderr, "[%s] %d/%d checks FAILED\n", suite, pc_failures, pc_checks);
        return 1;
    }
    printf("[%s] OK — %d checks passed\n", suite, pc_checks);
    return 0;
}

#endif
