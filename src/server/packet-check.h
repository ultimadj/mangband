/* File: packet-check.h */
/* Purpose: checks on values a client sends (net-game.c, and tests).
 *
 * Anything that comes off the network can be any value: a modified
 * client can send whatever it likes. Check it before using it as an
 * index.
 */

#ifndef INCLUDED_PACKET_CHECK_H
#define INCLUDED_PACKET_CHECK_H

/*
 * Is 'cmd' the id of a real custom command? Ids index custom_commands[],
 * which has MAX_CUSTOM_COMMANDS entries, and unused entries have no key.
 */
static bool custom_command_id_ok(int cmd)
{
	if (cmd < 0 || cmd >= MAX_CUSTOM_COMMANDS) return FALSE;
	return (custom_commands[cmd].m_catch != 0);
}

#endif /* INCLUDED_PACKET_CHECK_H */
