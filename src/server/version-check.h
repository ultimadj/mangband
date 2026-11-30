/* File: version-check.h */
/* Purpose: comparing protocol version numbers (net-server.c, and tests).
 *
 * A protocol version is 16 bits: 4 each of major, minor, patch and extra
 * (see SERVER_VERSION). The build number is not part of it.
 */

#ifndef INCLUDED_VERSION_CHECK_H
#define INCLUDED_VERSION_CHECK_H

/*
 * Is 'version' *at least* major.minor.patch? "Extra" is not checked.
 * Pass -1 as 'at_minor' or 'at_patch' to ignore that part.
 * The parts are compared in order, so 2.1.0 is newer than 1.5.3.
 */
static bool version_atleast(u16b version, int at_major, int at_minor, int at_patch)
{
	int major = (version & 0xF000) >> 12;
	int minor = (version & 0xF00) >> 8;
	int patch = (version & 0xF0) >> 4;

	if (major != at_major) return (major > at_major);
	if (at_minor < 0) return TRUE;
	if (minor != at_minor) return (minor > at_minor);
	if (at_patch < 0) return TRUE;
	return (patch >= at_patch);
}

/*
 * Can a server with "extra" value 'server_extra' talk to a client of
 * version 'version'? Alpha/beta/devel/stable never mix, and the client must
 * be 1.5.0 or newer.
 */
static bool version_compatible(u16b version, int server_extra)
{
	if ((version & 0xF) != server_extra) return FALSE;
	return version_atleast(version, 1, 5, 0);
}

#endif /* INCLUDED_VERSION_CHECK_H */
