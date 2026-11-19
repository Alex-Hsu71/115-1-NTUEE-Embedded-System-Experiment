/* Minimal host test helpers: each test_*.c is its own executable. */
#ifndef TEST_UTIL_H
#define TEST_UTIL_H

#include <math.h>
#include <stdio.h>

static int g_test_failures = 0;
static const char *g_test_name = "";

#define TEST_BEGIN(name) do { g_test_name = (name); } while (0)

#define CHECK(cond)                                                          \
  do {                                                                       \
    if (!(cond)) {                                                           \
      g_test_failures++;                                                     \
      printf("FAIL %s:%d [%s] %s\n", __FILE__, __LINE__, g_test_name, #cond); \
    }                                                                        \
  } while (0)

#define CHECK_NEAR(a, b, tol)                                                \
  do {                                                                       \
    double _a = (double)(a), _b = (double)(b);                               \
    if (!(fabs(_a - _b) <= (double)(tol))) {                                 \
      g_test_failures++;                                                     \
      printf("FAIL %s:%d [%s] %s=%.4f vs %.4f (tol %.4f)\n", __FILE__,       \
             __LINE__, g_test_name, #a, _a, _b, (double)(tol));              \
    }                                                                        \
  } while (0)

#define TEST_MAIN_END()                                                      \
  do {                                                                       \
    printf("%s: %d failure(s)\n", __FILE__, g_test_failures);               \
    return g_test_failures ? 1 : 0;                                          \
  } while (0)

#endif /* TEST_UTIL_H */
