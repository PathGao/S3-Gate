/* Copied unchanged from OpenRide (github.com/PathGao/openride, commit 2812376, firmware/host_test/check.h), Apache-2.0.
 * 主机上跑：见 README「电脑上跑算法测试」。 */
/* Minimal assertions: a failed CHECK prints and counts, the test binary exits non-zero. */
#ifndef CHECK_H
#define CHECK_H
#include <math.h>
#include <stdio.h>

static int check_failures, check_count;
#define CHECK(c) do { check_count++; if (!(c)) { check_failures++; \
    printf("%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); } } while (0)
#define CHECK_EQ(a, b) do { long long a_ = (long long)(a), b_ = (long long)(b); check_count++; if (a_ != b_) { \
    check_failures++; printf("%s:%d: %s == %s failed: %lld vs %lld\n", __FILE__, __LINE__, #a, #b, a_, b_); } } while (0)
#define CHECK_NEAR(a, b, tol) do { double a_ = (a), b_ = (b); check_count++; if (!(fabs(a_ - b_) <= (tol))) { \
    check_failures++; printf("%s:%d: %s ~ %s failed: %g vs %g\n", __FILE__, __LINE__, #a, #b, a_, b_); } } while (0)
#define RUN(fn) do { int f0_ = check_failures; fn(); if (check_failures != f0_) printf("  in %s\n", #fn); } while (0)
#define DONE() (printf("%d checks, %d failed\n", check_count, check_failures), check_failures != 0)
#endif
