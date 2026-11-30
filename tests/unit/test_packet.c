/* File: test_packet.c */
/* Purpose: the server's checks on what clients send (packet-check.h),
 * against the server's real command table (src/server/tables.c). */

#include "../../src/server/mangband.h"
#include "../../src/server/packet-check.h"
#include "test.h"

static void test_setup(void) { }

/* A command id is a byte, so a client can send 0-255. Only ids of real
 * commands are accepted: anything past the table used to be read anyway,
 * which could crash the server (security review, BUGS.md #17). */
static void command_ids_past_the_table_are_rejected(void)
{
	int id;

	CHECK(!custom_command_id_ok(MAX_CUSTOM_COMMANDS));
	CHECK(!custom_command_id_ok(255));
	CHECK(!custom_command_id_ok(-1));
	for (id = MAX_CUSTOM_COMMANDS; id < 256; id++)
		CHECK(!custom_command_id_ok(id));
}

/* Every real command is accepted, and unused slots in the table aren't */
static void real_commands_are_accepted(void)
{
	int id, real = 0;

	for (id = 0; id < MAX_CUSTOM_COMMANDS; id++)
	{
		if (custom_commands[id].m_catch)
		{
			real++;
			CHECK(custom_command_id_ok(id));
		}
		else CHECK(!custom_command_id_ok(id));
	}
	CHECK(real > 10);	/* The table really has commands in it */
	CHECK(custom_command_id_ok(0));
}

/* Commands the controller relies on are in the table */
static void common_commands_exist(void)
{
	const char keys[] = "mEqrTk";
	const char *k;

	for (k = keys; *k; k++)
	{
		int id, found = -1;
		for (id = 0; id < MAX_CUSTOM_COMMANDS; id++)
			if (custom_commands[id].m_catch == *k) found = id;
		CHECK(found >= 0 && custom_command_id_ok(found));
	}
}

/* First command with this key and scheme, or -1 */
static int find_cmd(char key, int scheme)
{
	int id;
	for (id = 0; id < MAX_CUSTOM_COMMANDS && custom_commands[id].m_catch; id++)
		if (custom_commands[id].m_catch == key && custom_commands[id].scheme == scheme) return id;
	return -1;
}

/* #8: every command's scheme has an entry in the scheme table (the help,
 * map and other screens used scheme 29, one past the end) */
static void every_scheme_has_a_format(void)
{
	int id;

	CHECK_INT(SCHEME_LAST, SCHEME_PPTR_CHAR);
	for (id = 0; id < MAX_CUSTOM_COMMANDS && custom_commands[id].m_catch; id++)
		CHECK(command_scheme_ok(custom_commands[id].scheme));
	CHECK_STR(custom_command_schemes[SCHEME_PPTR_CHAR], "%c");
	CHECK(find_cmd('?', SCHEME_PPTR_CHAR) >= 0);
}

/* #1: the server checks that every field of a command was read */
static void scheme_field_counts(void)
{
	CHECK_INT(scheme_field_count(custom_command_schemes[SCHEME_EMPTY]), 0);
	CHECK_INT(scheme_field_count(custom_command_schemes[SCHEME_ITEM]), 1);
	CHECK_INT(scheme_field_count(custom_command_schemes[SCHEME_ITEM_STRING]), 2);
	CHECK_INT(scheme_field_count(custom_command_schemes[SCHEME_ITEM_VALUE_STRING]), 3);
	CHECK_INT(scheme_field_count(custom_command_schemes[SCHEME_FULL]), 4);
}

/* #2: item numbers must be in the pack (0-35), the store's stock (0-47)
 * for store commands, or negative for "on the floor" */
static void item_numbers_must_be_in_range(void)
{
	const custom_command_type *drop = &custom_commands[find_cmd('d', SCHEME_ITEM_VALUE)];
	const custom_command_type *buy = &custom_commands[find_cmd('p', SCHEME_ITEM_VALUE_STRING)];
	const custom_command_type *cast = &custom_commands[find_cmd('m', SCHEME_ITEM_DIR_SMALL)];
	const custom_command_type *plain = NULL;
	int id;

	for (id = 0; id < MAX_CUSTOM_COMMANDS && custom_commands[id].m_catch; id++)
	{
		const custom_command_type *cc = &custom_commands[id];
		if (!scheme_has_item(cc->scheme) && !(cc->flag & COMMAND_SECOND_DIR)) { plain = cc; break; }
	}

	CHECK(command_items_ok(drop, 0, 0));
	CHECK(command_items_ok(drop, INVEN_TOTAL - 1, 0));
	CHECK(!command_items_ok(drop, INVEN_TOTAL, 0));
	CHECK(!command_items_ok(drop, 127, 0));
	CHECK(command_items_ok(drop, -1, 0));	/* The floor */

	CHECK(command_items_ok(buy, STORE_INVEN_MAX - 1, 0));
	CHECK(!command_items_ok(buy, STORE_INVEN_MAX, 0));
	CHECK(!command_items_ok(buy, -1, 0));

	/* Casting: a second item (e.g. what to identify) travels in "dir" */
	CHECK(cast->flag & COMMAND_SECOND_DIR);
	CHECK(command_items_ok(cast, 0, 5));
	CHECK(command_items_ok(cast, 0, -15));	/* A direction (auto-aim) */
	CHECK(!command_items_ok(cast, 0, INVEN_TOTAL));
	CHECK(!command_items_ok(cast, 0, 127));

	/* Commands without items don't care */
	CHECK(plain != NULL);
	if (plain) CHECK(command_items_ok(plain, 127, 127));
}

/* #6: a spell must be one of the book's; only cast/pray take "on an ally" */
static void spell_numbers_must_be_in_the_book(void)
{
	CHECK(spell_choice_ok(0, 5, FALSE));
	CHECK(spell_choice_ok(4, 5, FALSE));
	CHECK(!spell_choice_ok(5, 5, FALSE));
	CHECK(!spell_choice_ok(200, 5, FALSE));
	CHECK(!spell_choice_ok(-1, 5, FALSE));
	CHECK(!spell_choice_ok(SPELL_PROJECTED + 1, 5, FALSE));	/* Studying */
	CHECK(spell_choice_ok(SPELL_PROJECTED + 1, 5, TRUE));
	CHECK(!spell_choice_ok(SPELL_PROJECTED + 5, 5, TRUE));
	CHECK(!spell_choice_ok(0, 0, TRUE));	/* Empty book */
}

/* #3: "send me information" requests are one of the known kinds */
static void info_requests_must_be_known_kinds(void)
{
	int mode;
	for (mode = 0; mode <= BASIC_INFO_OPTIONS; mode++) CHECK(basic_info_mode_ok(mode));
	CHECK(!basic_info_mode_ok(BASIC_INFO_OPTIONS + 1));
	CHECK(!basic_info_mode_ok(15));
	CHECK(!basic_info_mode_ok(-1));
	CHECK(!basic_info_mode_ok(127));
}

/* #4: passwords match plain or hashed, either way round, and nothing else */
static void passwords_match_plain_or_hashed(void)
{
	char hashed[80];

	my_strcpy(hashed, "secret", sizeof(hashed));
	MD5Password(hashed);
	CHECK(strstr(hashed, "$1$") != NULL);

	CHECK(password_matches("secret", "secret"));
	CHECK(password_matches("secret", hashed));	/* New client, old save */
	CHECK(password_matches(hashed, "secret"));	/* Old client, new save */
	CHECK(password_matches(hashed, hashed));
	CHECK(!password_matches("secret", "Secret"));
	CHECK(!password_matches("secret", ""));
	CHECK(!password_matches(hashed, "wrong"));
}

/* #29: auto-aimed spells (-11..-19) aim at the closest monster; with none
 * in view they use the target; with no target either they ask for a
 * direction (0) instead of wasting the cast. Other directions pass. */
static void auto_aim_asks_when_nothing_to_aim_at(void)
{
	CHECK_INT(auto_aim_dir(-15, TRUE, TRUE), -5);	/* Closest monster */
	CHECK_INT(auto_aim_dir(-15, TRUE, FALSE), -5);
	CHECK_INT(auto_aim_dir(-15, FALSE, TRUE), -5);	/* The current target */
	CHECK_INT(auto_aim_dir(-15, FALSE, FALSE), 0);	/* Ask */
	CHECK_INT(auto_aim_dir(-16, FALSE, FALSE), -6);	/* A real direction */
	CHECK_INT(auto_aim_dir(-11, FALSE, FALSE), -1);
	CHECK_INT(auto_aim_dir(-5, FALSE, FALSE), -5);	/* Not auto-aim */
	CHECK_INT(auto_aim_dir(3, FALSE, FALSE), 3);
	CHECK_INT(auto_aim_dir(-20, FALSE, FALSE), -20);
}

/* For the smoke test: "id key scheme" for each command */
static void print_ids(void)
{
	int id;
	for (id = 0; id < MAX_CUSTOM_COMMANDS && custom_commands[id].m_catch; id++)
		printf("%d %d %d\n", id, (int)(byte)custom_commands[id].m_catch, custom_commands[id].scheme);
}

int main(int argc, char *argv[])
{
	if (argc > 1 && !strcmp(argv[1], "--ids"))
	{
		print_ids();
		return 0;
	}

	RUN(command_ids_past_the_table_are_rejected);
	RUN(real_commands_are_accepted);
	RUN(common_commands_exist);
	RUN(every_scheme_has_a_format);
	RUN(scheme_field_counts);
	RUN(item_numbers_must_be_in_range);
	RUN(spell_numbers_must_be_in_the_book);
	RUN(info_requests_must_be_known_kinds);
	RUN(passwords_match_plain_or_hashed);
	RUN(auto_aim_asks_when_nothing_to_aim_at);
	return test_report("packet");
}
