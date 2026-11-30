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

int main(void)
{
	RUN(command_ids_past_the_table_are_rejected);
	RUN(real_commands_are_accepted);
	RUN(common_commands_exist);
	return test_report("packet");
}
