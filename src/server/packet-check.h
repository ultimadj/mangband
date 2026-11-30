/* File: packet-check.h */
/* Purpose: checks on values a client sends (net-game.c, net-server.c,
 * cmd5.c, and tests).
 *
 * Anything that comes off the network can be any value: a modified
 * client can send whatever it likes. Check it before using it as an
 * index, a length or a password.
 */

#ifndef INCLUDED_PACKET_CHECK_H
#define INCLUDED_PACKET_CHECK_H

#include "../common/md5.h"

/*
 * Is 'cmd' the id of a real custom command? Ids index custom_commands[],
 * which has MAX_CUSTOM_COMMANDS entries, and unused entries have no key.
 */
static bool custom_command_id_ok(int cmd)
{
	if (cmd < 0 || cmd >= MAX_CUSTOM_COMMANDS) return FALSE;
	return (custom_commands[cmd].m_catch != 0);
}

/*
 * Every command's scheme has an entry in custom_command_schemes[]
 * (which tells the server how to read the rest of the packet).
 */
static bool command_scheme_ok(int scheme)
{
	return (scheme >= 0 && scheme <= SCHEME_LAST);
}

/* How many fields a scheme's format string reads ("%c%l%n" = 3) */
static int scheme_field_count(cptr ccs)
{
	int n = 0;
	if (!ccs) return 0;
	for (; *ccs; ccs++) if (*ccs == '%') n++;
	return n;
}

/* Does the scheme carry an item (the "item" field)? */
static bool scheme_has_item(int scheme)
{
	switch (scheme)
	{
		case SCHEME_FULL:
		case SCHEME_ITEM:
		case SCHEME_ITEM_DIR: case SCHEME_ITEM_VALUE: case SCHEME_ITEM_SMALL:
		case SCHEME_ITEM_STRING: case SCHEME_ITEM_CHAR:
		case SCHEME_ITEM_DIR_VALUE: case SCHEME_ITEM_DIR_SMALL:
		case SCHEME_ITEM_DIR_STRING: case SCHEME_ITEM_DIR_CHAR:
		case SCHEME_ITEM_VALUE_STRING: case SCHEME_ITEM_VALUE_CHAR:
		case SCHEME_ITEM_SMALL_STRING: case SCHEME_ITEM_SMALL_CHAR:
			return TRUE;
	}
	return FALSE;
}

/*
 * Are the item numbers in a command in range? A negative item means "on
 * the floor" (the command looks it up itself). Otherwise it's a slot in
 * the pack/equipment (INVEN_TOTAL slots), or in the store's stock for
 * store commands. A second item can travel in "dir": positive is an item,
 * negative a direction.
 */
static bool command_items_ok(const custom_command_type *cc, int item, int dir)
{
	if (scheme_has_item(cc->scheme))
	{
		if (cc->flag & COMMAND_ITEM_STORE)
		{
			if (item < 0 || item >= STORE_INVEN_MAX) return FALSE;
		}
		else if (item >= INVEN_TOTAL) return FALSE;
	}
	if ((cc->flag & COMMAND_SECOND_DIR) && dir >= INVEN_TOTAL) return FALSE;
	return TRUE;
}

/*
 * Is 'spell' one of the 'num' spells in a book? Casting and praying may add
 * SPELL_PROJECTED (cast on an ally); studying may not.
 */
static bool spell_choice_ok(int spell, int num, bool allow_projected)
{
	if (allow_projected && spell >= SPELL_PROJECTED) spell -= SPELL_PROJECTED;
	return (spell >= 0 && spell < num);
}

/* "Send me information" requests: one of the BASIC_INFO_* kinds */
static bool basic_info_mode_ok(int mode)
{
	return (mode >= 0 && mode <= BASIC_INFO_OPTIONS);
}

/*
 * Does password 'given' (from a client) match 'stored'? Either can be
 * plain text or an MD5 hash ("$1$..."), as in rd_savefile_new_scoop_aux().
 */
static bool password_matches(cptr stored, cptr given)
{
	char hs[80], hg[80];

	my_strcpy(hs, stored, sizeof(hs));
	MD5Password(hs);
	my_strcpy(hg, given, sizeof(hg));
	MD5Password(hg);

	if (strstr(stored, "$1$")) return (!strcmp(stored, given) || !strcmp(stored, hg));
	if (strstr(given, "$1$")) return (!strcmp(hs, given));
	return (!strcmp(stored, given));
}

/*
 * Auto-aimed spell directions (-11..-19, sent by the controller's hot
 * lists): aim at the closest monster if there is one ('found_closest'),
 * else use direction 1-9 (5 = the current target). With no monster in view
 * and no target either, return 0 so the server asks for a direction instead
 * of wasting the cast. Other directions pass through unchanged.
 */
static int auto_aim_dir(int dir, bool found_closest, bool target_ok)
{
	if (!(dir < -10 && dir > -20)) return dir;
	if (found_closest) return -5;
	dir += 10;
	if (dir == -5 && !target_ok) return 0;
	return dir;
}

#endif /* INCLUDED_PACKET_CHECK_H */
