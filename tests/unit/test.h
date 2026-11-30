/* File: test.h */
/* Purpose: a tiny test framework. Each test is a function; CHECK records a
 * failure and carries on, so one run shows every broken behavior. */

#ifndef INCLUDED_TEST_H
#define INCLUDED_TEST_H

#include <stdio.h>
#include <string.h>

static int test_failures = 0;
static int test_checks = 0;
static const char *test_current = "";

#define CHECK(cond) do { \
	test_checks++; \
	if (!(cond)) { \
		test_failures++; \
		printf("  FAIL %s (%s:%d): %s\n", test_current, __FILE__, __LINE__, #cond); \
	} \
} while (0)

#define CHECK_INT(got, want) do { \
	long g_ = (long)(got), w_ = (long)(want); \
	test_checks++; \
	if (g_ != w_) { \
		test_failures++; \
		printf("  FAIL %s (%s:%d): %s is %ld, expected %ld\n", \
			test_current, __FILE__, __LINE__, #got, g_, w_); \
	} \
} while (0)

#define CHECK_STR(got, want) do { \
	const char *g_ = (got), *w_ = (want); \
	if (!g_) g_ = "(null)"; \
	test_checks++; \
	if (strcmp(g_, w_)) { \
		test_failures++; \
		printf("  FAIL %s (%s:%d): %s is \"%s\", expected \"%s\"\n", \
			test_current, __FILE__, __LINE__, #got, g_, w_); \
	} \
} while (0)

/* Run one test, after test_setup() resets shared state */
#define RUN(fn) do { \
	test_current = #fn; \
	test_setup(); \
	fn(); \
} while (0)

static int test_report(const char *suite)
{
	if (test_failures)
		printf("%s: %d of %d checks FAILED\n", suite, test_failures, test_checks);
	else
		printf("%s: all %d checks passed\n", suite, test_checks);
	return test_failures ? 1 : 0;
}

#endif /* INCLUDED_TEST_H */
