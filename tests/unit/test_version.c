/* File: test_version.c */
/* Purpose: the server's client-version checks and the 2.1 version bump. */

#include "../../src/common/h-basic.h"
#include "../../src/common/defines.h"
#include "../../src/server/mdefines.h"
#include "../../src/client/c-defines.h"
#include "../../src/server/version-check.h"
#include "test.h"

#define V(ma, mi, pa, ex) ((u16b)(((ma) << 12) | ((mi) << 8) | ((pa) << 4) | (ex)))

static void test_setup(void) { }

/* Client and server are version 2.1; the protocol uses 2.1.0 and the build
 * number is shown separately as 2.1.<build>. */
static void versions_are_2_1(void)
{
	CHECK_INT(SERVER_VERSION_MAJOR, 2);
	CHECK_INT(SERVER_VERSION_MINOR, 1);
	CHECK_INT(SERVER_VERSION_PATCH, 0);
	CHECK_INT(CLIENT_VERSION_MAJOR, 2);
	CHECK_INT(CLIENT_VERSION_MINOR, 1);
	CHECK_INT(CLIENT_VERSION_PATCH, 0);
	CHECK_INT(SERVER_VERSION, 0x2100);
	CHECK_INT(CLIENT_VERSION, SERVER_VERSION);
	CHECK(MANGBAND_BUILD >= 1);
}

/* Newer major versions are newer, whatever their minor and patch numbers.
 * (The old check compared each part on its own, so 2.1.0 failed "at least
 * 1.5.3" and new clients were sent the old protocol.) */
static void atleast_compares_parts_in_order(void)
{
	CHECK(version_atleast(V(2, 1, 0, 0), 1, 5, 3));
	CHECK(version_atleast(V(2, 0, 0, 0), 1, 5, 3));
	CHECK(version_atleast(V(1, 6, 0, 0), 1, 5, 3));
	CHECK(version_atleast(V(1, 5, 3, 0), 1, 5, 3));
	CHECK(!version_atleast(V(1, 5, 2, 0), 1, 5, 3));
	CHECK(!version_atleast(V(1, 4, 9, 0), 1, 5, 3));
	CHECK(!version_atleast(V(0, 9, 9, 0), 1, 5, 3));
	CHECK(!version_atleast(V(2, 1, 0, 0), 2, 2, 0));
}

/* -1 means "don't care" for minor or patch */
static void atleast_ignores_minus_one(void)
{
	CHECK(version_atleast(V(1, 0, 0, 0), 1, -1, -1));
	CHECK(version_atleast(V(1, 5, 0, 0), 1, 5, -1));
	CHECK(!version_atleast(V(1, 4, 9, 0), 1, 5, -1));
}

/* "Extra" (alpha/beta/devel) is not part of "at least" */
static void atleast_ignores_extra(void)
{
	CHECK(version_atleast(V(1, 5, 3, 3), 1, 5, 3));
}

/* The server takes clients from 1.5.0 up, with the same "extra" */
static void compatible_clients(void)
{
	CHECK(version_compatible(CLIENT_VERSION, SERVER_VERSION_EXTRA));
	CHECK(version_compatible(V(1, 5, 3, 0), 0));
	CHECK(version_compatible(V(1, 5, 0, 0), 0));
	CHECK(!version_compatible(V(1, 4, 9, 0), 0));
	CHECK(!version_compatible(V(2, 1, 0, 2), 0));	/* A beta client */
	CHECK(version_compatible(V(2, 1, 0, 2), 2));
}

int main(void)
{
	RUN(versions_are_2_1);
	RUN(atleast_compares_parts_in_order);
	RUN(atleast_ignores_minus_one);
	RUN(atleast_ignores_extra);
	RUN(compatible_clients);
	return test_report("version");
}
