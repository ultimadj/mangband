/* File: test_pad.c */
/* Purpose: tests for the controller layer (src/client/c-pad.c).
 *
 * The file under test is included directly, so its static functions and
 * state can be checked. Everything else it uses from the client is
 * replaced with small fakes below (key queue, config file, inventory,
 * spells, commands, menus).
 *
 * Each test is named after the behavior it documents.
 */

#include "../../src/client/c-angband.h"
#include "../../src/client/c-pad.c"
#include "test.h"


/*** Fakes ***/

/* Item kinds and pack size come from the server; these match it */
#define TV_SWORD        23
#define TV_SCROLL       70
#define TV_POTION       75
#define TV_FOOD         80
#define TV_MAGIC_BOOK   90
#define TV_PRAYER_BOOK  91
#define TEST_INVEN      36
s16b INVEN_WIELD = 24;
s16b INVEN_TOTAL = TEST_INVEN;

/* Keys the controller layer sends */
static char keys[256];
static int nkeys = 0;

static term test_term;
term *Term = &test_term;

errr Term_keypress(int k)
{
	if (nkeys < (int)sizeof(keys) - 1) keys[nkeys++] = (char)k;
	keys[nkeys] = '\0';
	return 0;
}

static void keys_clear(void)
{
	nkeys = 0;
	keys[0] = '\0';
}

static bool keys_are(const char *want)
{
	return (strlen(want) == (size_t)nkeys && !memcmp(keys, want, nkeys));
}

errr Term_fresh(void) { return 0; }
errr Term_save(void) { return 0; }
errr Term_load(void) { return 0; }
/* Text drawn on the screen, by row (for the sidebar summary) */
static char screen_rows[60][80];
static byte screen_attr[60];
errr Term_putstr(int x, int y, int n, byte a, cptr s)
{
	if (y >= 0 && y < 60 && x == 0)
	{
		my_strcpy(screen_rows[y], s, (n > 0 && n < 80) ? n + 1 : 80);
		screen_attr[y] = a;
	}
	return 0;
}
u32b window_flag[8];

/* Rumbles */
static int buzzes = 0, last_buzz = 0;
static void test_rumble(int strength, int ms) { buzzes++; last_buzz = strength; }
errr Term_putch(int x, int y, byte a, char c) { return 0; }
void window_make(int ox, int oy, int ex, int ey) { }

/* Config file */
#define CONF_MAX 128
static struct { char sec[64], key[64], val[128]; } conf[CONF_MAX];
static int nconf = 0;
static int conf_saves = 0;

static int conf_find(cptr sec, cptr key)
{
	int i;
	for (i = 0; i < nconf; i++)
		if (!strcmp(conf[i].sec, sec) && !strcmp(conf[i].key, key)) return i;
	return -1;
}

cptr conf_get_string(cptr sec, cptr key, cptr def)
{
	int i = conf_find(sec, key);
	return (i >= 0) ? conf[i].val : def;
}

s32b conf_get_int(cptr sec, cptr key, s32b def)
{
	int i = conf_find(sec, key);
	return (i >= 0) ? atoi(conf[i].val) : def;
}

void conf_set_string(cptr sec, cptr key, cptr val)
{
	int i = conf_find(sec, key);
	if (i < 0 && nconf < CONF_MAX)
	{
		i = nconf++;
		my_strcpy(conf[i].sec, sec, sizeof(conf[i].sec));
		my_strcpy(conf[i].key, key, sizeof(conf[i].key));
	}
	if (i >= 0) my_strcpy(conf[i].val, val, sizeof(conf[i].val));
}

void conf_save(void) { conf_saves++; }

/* Messages */
static char last_msg[160];
void c_msg_print(cptr msg) { my_strcpy(last_msg, msg ? msg : "", sizeof(last_msg)); }

/* Keys a menu reads */
static char inkeys[32];
static int inkey_pos = 0, inkey_len = 0;

static void inkey_script(const char *s)
{
	my_strcpy(inkeys, s, sizeof(inkeys));
	inkey_len = (int)strlen(s);
	inkey_pos = 0;
}

char inkey(void)
{
	/* Out of script: give up (stops runaway loops) */
	if (inkey_pos >= inkey_len) return ESCAPE;
	return inkeys[inkey_pos++];
}

/* The player */
static player_type test_player;
player_type *p_ptr = &test_player;
char nick[MAX_CHARS];
s16b pclass = 1;
static player_class test_classes[4];
player_class *c_info = test_classes;

/* Inventory: names come from these buffers */
static object_type test_inven[TEST_INVEN];
object_type *inventory = test_inven;
static char test_names[TEST_INVEN][80];
static char test_names_one[TEST_INVEN][80];
static char *test_name_ptrs[TEST_INVEN];
static char *test_name_one_ptrs[TEST_INVEN];
char **inventory_name = test_name_ptrs;
char **inventory_name_one = test_name_one_ptrs;

char spell_info[26][SPELLS_PER_BOOK+1][MAX_CHARS];
byte spell_flag[26 * (SPELLS_PER_BOOK+1)];
int spellcasting_spell = -1;

byte item_tester_tval;
bool screen_icky = FALSE;
s16b section_icky_col;
byte section_icky_row;
s16b command_cmd;

/* Commands: only the ones the controller uses */
custom_command_type custom_command[MAX_CUSTOM_COMMANDS];
int custom_commands = 0;

#define CMD_CAST	0
#define CMD_STUDY	1
#define CMD_EAT 	2
#define CMD_QUAFF	3
#define CMD_READ	4
#define CMD_KILL	5
#define CMD_PRAY	6

static void add_cmd(char key, byte tval, u32b flag, cptr name)
{
	custom_command_type *cc = &custom_command[custom_commands++];
	WIPE(cc, custom_command_type);
	cc->m_catch = key;
	cc->tval = tval;
	cc->flag = flag;
	my_strcpy(cc->display, name, sizeof(cc->display));
}

/* An item suits a command when its tval does (tval 0: any item) */
bool command_tester_okay(int id, int item)
{
	if (!inventory[item].tval) return FALSE;
	return (!custom_command[id].tval || custom_command[id].tval == inventory[item].tval);
}

char cmd_cast_key(void) { return 'm'; }

/* What the last command run looked like */
static struct
{
	int calls;
	int cmd;
	int item;     	/* pad_preselect_item */
	int spell;    	/* spellcasting_spell */
	bool auto_aim;
	int source;   	/* pad_hot_source */
	int pin_list; 	/* pad_hot_pin_list */
} ran;

void cmd_custom(byte i)
{
	ran.calls++;
	ran.cmd = i;
	ran.item = pad_preselect_item;
	ran.spell = spellcasting_spell;
	ran.auto_aim = pad_auto_aim;
	ran.source = pad_hot_source;
	ran.pin_list = pad_hot_pin_list;
}

static struct { int calls; byte cmd; char item, dir; s32b value; } sent;
int send_custom_command(byte i, char item, char dir, s32b value, char *entry)
{
	sent.calls++;
	sent.cmd = i;
	sent.item = item;
	sent.dir = dir;
	sent.value = value;
	return 1;
}

static int chosen_item = -1;
static int chosen_extra = -1;	/* Pick this extra row instead of an item */
static int offered_extra_n = 0;
static cptr offered_extra[PAD_ITEM_EXTRA_MAX];
bool c_get_item(int *cp, cptr pmt, bool equip, bool inven, bool floor_)
{
	int k;
	offered_extra_n = pad_item_extra_n;
	for (k = 0; k < pad_item_extra_n; k++) offered_extra[k] = pad_item_extra[k];
	if (chosen_extra >= 0 && chosen_extra < pad_item_extra_n)
	{
		pad_item_extra_chosen = chosen_extra;
		return FALSE;
	}
	if (chosen_item < 0) return FALSE;
	*cp = chosen_item;
	return TRUE;
}

/* Menus: remember what was offered (names and keys), then choose the
 * entry with key 'menu_choose' (0: cancel) */
static int menu_count = 0;
static cptr menu_names[PAD_MENU_MAX];
static char menu_keys[PAD_MENU_MAX + 1];
static char menu_choose = 0;
const menu_skin *find_menu_skin(skin_id id) { return NULL; }
bool menu_init2(menu_type *menu, const menu_skin *skin, const menu_iter *iter, const region *loc)
{
	return TRUE;
}
event_type menu_select(menu_type *menu, int *cursor, int no_handle)
{
	event_type e;
	int i;
	menu_count = menu->count;
	for (i = 0; i < menu->count && i < PAD_MENU_MAX; i++) menu_names[i] = pad_pick_names[i];
	my_strcpy(menu_keys, menu->selections ? menu->selections : "", sizeof(menu_keys));
	WIPE(&e, event_type);
	e.type = EVT_ESCAPE;
	for (i = 0; menu_choose && i < menu->count; i++)
	{
		if (menu_keys[i] == menu_choose)
		{
			e.type = EVT_SELECT;
			e.index = i;
		}
	}
	return e;
}


/*** Helpers ***/

/* One controller poll: buttons down at time 't' (ms), sticks centred */
static void frame(u32b buttons, u32b t)
{
	pad_update(buttons, 5, 5, -1, t);
}

static void frame_sticks(u32b buttons, int ldir, int rdir, int rfrac, u32b t)
{
	pad_update(buttons, ldir, rdir, rfrac, t);
}

/* Put an item in the pack */
static void give(int slot, byte tval, byte sval, int number, cptr name_one)
{
	WIPE(&inventory[slot], object_type);
	inventory[slot].tval = tval;
	inventory[slot].sval = sval;
	inventory[slot].number = number;
	strnfmt(test_names[slot], 80, "%d %s", number, name_one + 2);
	my_strcpy(test_names_one[slot], name_one, 80);
}

/* Move an item (and its names, as the client's would) to another slot */
static void move_item(int from, int to)
{
	inventory[to] = inventory[from];
	my_strcpy(test_names[to], test_names[from], 80);
	my_strcpy(test_names_one[to], test_names_one[from], 80);
	WIPE(&inventory[from], object_type);
	test_names[from][0] = test_names_one[from][0] = '\0';
}

/* Give a spell to the book in 'slot' (spell lines as the server sends them) */
static void give_spell(int slot, int s, cptr name, int mana, bool learned)
{
	strnfmt(spell_info[slot][s], MAX_CHARS, "  %c) %-30s%2d %4d %3d%%",
		I2A(s), name, 1, mana, 20);
	spell_flag[slot * SPELLS_PER_BOOK + s] = learned ? PY_SPELL_LEARNED : 0;
}

/* A mage with a book of three spells in slot 0, food in 1, potions in 2 */
static void give_mage_kit(void)
{
	give(0, TV_MAGIC_BOOK, 0, 1, "a Magic for Beginners");
	give_spell(0, 0, "Magic Missile", 1, TRUE);
	give_spell(0, 1, "Detect Monsters", 1, TRUE);
	give_spell(0, 2, "Satisfy Hunger", 5, TRUE);
	give_spell(0, 3, "Lightning Bolt", 6, FALSE);
	give(1, TV_FOOD, 35, 3, "a Ration of Food");
	give(2, TV_POTION, 10, 2, "a Potion of Cure Light Wounds");
}

/* Reset everything between tests */
static void test_setup(void)
{
	int i;

	keys_clear();
	nconf = 0;
	conf_saves = 0;
	last_msg[0] = '\0';
	inkey_script("");
	WIPE(&ran, ran);
	WIPE(&sent, sent);
	chosen_item = -1;
	chosen_extra = -1;
	offered_extra_n = 0;
	menu_count = 0;
	menu_keys[0] = '\0';
	menu_choose = 0;
	buzzes = last_buzz = 0;
	pad_rumble_hook = test_rumble;
	memset(screen_rows, 0, sizeof(screen_rows));
	window_flag[0] = PW_PLAYER_2;	/* The sidebar is shown */
	screen_icky = FALSE;
	section_icky_row = 0;
	section_icky_col = 0;

	WIPE(&test_term, term);
	test_term.wid = 80;
	test_term.hgt = 24;

	WIPE(&test_player, player_type);
	test_player.csp = 10;
	my_strcpy(nick, "Tester", sizeof(nick));

	for (i = 0; i < TEST_INVEN; i++)
	{
		WIPE(&inventory[i], object_type);
		test_names[i][0] = test_names_one[i][0] = '\0';
		test_name_ptrs[i] = test_names[i];
		test_name_one_ptrs[i] = test_names_one[i];
	}
	memset(spell_info, 0, sizeof(spell_info));
	memset(spell_flag, 0, sizeof(spell_flag));
	spellcasting_spell = -1;

	WIPE(test_classes, test_classes);
	pclass = 1;
	test_classes[1].spell_book = TV_MAGIC_BOOK;

	custom_commands = 0;
	add_cmd('m', TV_MAGIC_BOOK, COMMAND_TEST_SPELL | COMMAND_SPELL_BOOK | COMMAND_TARGET_ALLOW |
		COMMAND_NEED_ITEM | COMMAND_ITEM_INVEN | COMMAND_NEED_SPELL, "Cast a spell");
	add_cmd('G', TV_MAGIC_BOOK, COMMAND_TEST_SPELL | COMMAND_SPELL_BOOK |
		COMMAND_NEED_ITEM | COMMAND_ITEM_INVEN | COMMAND_NEED_SPELL, "Study a book");
	add_cmd('E', TV_FOOD, COMMAND_NEED_ITEM | COMMAND_ITEM_INVEN, "Eat");
	add_cmd('q', TV_POTION, COMMAND_NEED_ITEM | COMMAND_ITEM_INVEN, "Quaff");
	add_cmd('r', TV_SCROLL, COMMAND_NEED_ITEM | COMMAND_ITEM_INVEN, "Read");
	add_cmd('k', 0, COMMAND_NEED_ITEM | COMMAND_ITEM_INVEN, "Destroy");
	add_cmd('p', TV_PRAYER_BOOK, COMMAND_TEST_SPELL | COMMAND_SPELL_BOOK | COMMAND_TARGET_ALLOW |
		COMMAND_NEED_ITEM | COMMAND_ITEM_INVEN | COMMAND_NEED_SPELL, "Pray");

	/* Fresh controller state */
	for (i = 0; i < PAD_HOT_LISTS; i++)
	{
		WIPE(&pad_hot[i].recent, pad_hot_entry);
		WIPE(pad_hot[i].pin, pad_hot[i].pin);
		pad_hot[i].npins = 0;
	}
	pad_hot[2].item_cmd = 'E';
	my_strcpy(pad_hot[2].words, "Hunger", sizeof(pad_hot[2].words));
	pad_hot[3].item_cmd = 'q';
	my_strcpy(pad_hot[3].words, "Cure,Heal", sizeof(pad_hot[3].words));
	pad_hot[2].item_words[0] = pad_hot[3].item_words[0] = pad_hot[4].item_words[0] = '\0';
	pad_hot[4].item_cmd = 'r';
	my_strcpy(pad_hot[4].words, "Identify,Recall,Detect", sizeof(pad_hot[4].words));
	pad_hot[5].item_cmd = 'r';
	my_strcpy(pad_hot[5].words, "Phase,Teleport,Portal,Blink", sizeof(pad_hot[5].words));
	my_strcpy(pad_hot[5].item_words, "Phase,Teleport,Deep Descent", sizeof(pad_hot[5].item_words));
	pad_hot_loaded = FALSE;
	pad_hot_strip_dirty = TRUE;
	pad_hot_pin_list = -1;
	pad_hot_source = -1;
	pad_hot_hold = 220;
	pad_auto_aim = FALSE;
	pad_preselect_item = PAD_NO_ITEM;
	pad_used = FALSE;
	pad_release();
	pad_init();
	pad_ctx = PAD_CTX_PLAY;
}

/* Key strings (pad keys are bytes above 0x7F) */
static const char K_HOT[] = { PAD_KEY_HOT, 0 };
static const char K_TAP[] = { PAD_KEY_HOTTAP, 0 };
static const char K_BROWSE[] = { PAD_KEY_HOTBROWSE, 0 };
static const char K_SELECT[] = { PAD_KEY_SELECT, 0 };
static const char K_PIN[] = { PAD_KEY_PIN, 0 };
static const char K_UP[] = { PAD_KEY_UP, 0 };
static const char K_DOWN[] = { PAD_KEY_DOWN, 0 };
static const char K_JUMP[] = { PAD_KEY_JUMP, 0 };
static const char K_RECAST[] = { PAD_KEY_RECAST, 0 };
static const char K_ESC[] = { ESCAPE, 0 };


/*** Hot lists: tap and hold ***/

/* A quick tap of RT uses the most recent attack spell at once */
static void tap_rt_uses_most_recent_attack_spell(void)
{
	frame(PAD_RT, 1000);
	CHECK(keys_are(""));	/* Nothing until it's released */
	frame(0, 1100);
	CHECK(keys_are(K_TAP));
	CHECK_INT(pad_hot_key_list, HOT_RT);
}

/* Each hot-list button has its own list */
static void each_button_has_its_own_list(void)
{
	u32b buttons[4] = { PAD_RT, PAD_RB, PAD_DRIGHT, PAD_DLEFT };
	int want[4] = { 0, 1, 5, 3 };
	int i;

	for (i = 0; i < 4; i++)
	{
		keys_clear();
		frame(buttons[i], 1000 + i * 1000);
		frame(0, 1050 + i * 1000);
		CHECK(keys_are(K_TAP));
		CHECK_INT(pad_hot_key_list, want[i]);
	}
	CHECK_STR(pad_hot[0].title, "Attack spells");
	CHECK_STR(pad_hot[1].title, "Utility spells");
	CHECK_STR(pad_hot[5].title, "Escapes");	/* D-pad right: quick escape */
	CHECK_STR(pad_hot[3].title, "Potions");	/* D-pad left */
}

/* Holding RT for 220ms shows the list; letting go uses the highlighted row */
static void hold_shows_list_and_release_uses_it(void)
{
	frame(PAD_RT, 1000);
	frame(PAD_RT, 1219);
	CHECK(keys_are(""));
	frame(PAD_RT, 1220);
	CHECK(keys_are(K_HOT));
	CHECK_INT(pad_hot_state, HOT_OPEN);
	keys_clear();
	frame(0, 1500);
	CHECK(keys_are(K_SELECT));
	CHECK_INT(pad_hot_state, HOT_IDLE);
}

/* The hold time can be changed in the config file */
static void hold_time_is_configurable(void)
{
	conf_set_string("Controller", "hot_hold", "400");
	pad_init();
	frame(PAD_RB, 1000);
	frame(PAD_RB, 1300);
	CHECK(keys_are(""));
	frame(PAD_RB, 1400);
	CHECK(keys_are(K_HOT));
}

/* Hold + X opens the full browser; letting go afterwards does nothing */
static void hold_and_x_opens_browser(void)
{
	frame(PAD_RT, 1000);
	frame(PAD_RT | PAD_X, 1050);
	CHECK(keys_are(K_BROWSE));
	CHECK_INT(pad_hot_key_list, HOT_RT);
	keys_clear();
	frame(PAD_RT, 1400);	/* Past the hold time: no list now */
	frame(0, 1500);
	CHECK(keys_are(""));
}

/* While deciding tap or hold, nothing else happens in the game: the X
 * binding isn't sent and the left stick doesn't walk */
static void nothing_else_happens_while_deciding(void)
{
	frame(PAD_RT, 1000);
	frame_sticks(PAD_RT, 6, 5, -1, 1050);
	frame_sticks(PAD_RT | PAD_A, 6, 5, -1, 1100);
	CHECK(keys_are(""));
	frame_sticks(PAD_RT, 5, 6, -1, 1150);	/* Right stick: no "alter" either */
	CHECK(keys_are(""));
}

/* A held D-pad direction doesn't steer the browser it opened */
static void held_dpad_does_not_steer_browser(void)
{
	frame(PAD_DLEFT, 1000);
	frame(PAD_DLEFT | PAD_X, 1050);
	CHECK(keys_are(K_BROWSE));
	keys_clear();
	pad_ctx = PAD_CTX_ITEM;	/* The browser is up */
	frame(PAD_DLEFT, 1100);
	frame(PAD_DLEFT, 1600);
	CHECK(keys_are(""));	/* No '/' (switch pack/equipment) */
}

/* Lists only start in the game itself, not in prompts */
static void lists_start_only_in_play(void)
{
	pad_ctx = PAD_CTX_DIR;
	frame(PAD_RT, 1000);
	frame(0, 1100);
	CHECK(!keys_are(K_TAP));
	CHECK_INT(pad_hot_state, HOT_IDLE);
}

/* #33: with LB, the D-pad's lists sit over their partners: LB + left is
 * food (over potions), LB + right is scrolls (over escapes). Tap and hold
 * work like the others. */
static void lb_dpad_lists(void)
{
	frame(PAD_LB, 1000);
	frame(PAD_LB | PAD_DRIGHT, 1050);
	CHECK(keys_are(""));
	frame(PAD_LB, 1100);
	CHECK(keys_are(K_TAP));
	CHECK_INT(pad_hot_key_list, 4);
	CHECK_STR(pad_hot[4].title, "Scrolls");
	CHECK_INT(pad_hot[4].item_cmd, 'r');

	keys_clear();
	frame(PAD_LB | PAD_DRIGHT, 2000);
	frame(PAD_LB | PAD_DRIGHT, 2300);
	CHECK(keys_are(K_HOT));
	frame(0, 2400);

	keys_clear();
	frame(PAD_LB, 3000);
	frame(PAD_LB | PAD_DLEFT, 3050);
	frame(PAD_LB, 3100);
	CHECK(keys_are(K_TAP));
	CHECK_INT(pad_hot_key_list, 2);
	CHECK_STR(pad_hot[2].title, "Food");

	/* Without LB, D-pad right is the escapes list */
	keys_clear();
	frame(0, 3200);
	frame(PAD_DRIGHT, 3300);
	frame(0, 3350);
	CHECK(keys_are(K_TAP));
	CHECK_INT(pad_hot_key_list, 5);
}

/* hot_lists = 0 brings back the buttons from before hot lists */
static void hot_lists_can_be_turned_off(void)
{
	conf_set_string("Controller", "hot_lists", "0");
	pad_init();
	frame(PAD_RT, 1000);
	CHECK(keys_are(K_RECAST));
	keys_clear();
	frame(0, 1050);
	frame(PAD_DRIGHT, 1100);
	CHECK(keys_are("r1"));	/* Phase Door */
	keys_clear();
	frame(0, 1150);
	frame(PAD_DLEFT, 1200);
	CHECK(keys_are("q1"));	/* Healing potion */
	keys_clear();
	frame(PAD_LB, 1300);
	frame(PAD_LB | PAD_DRIGHT, 1350);
	CHECK(keys_are("E"));	/* Eat */
	keys_clear();
	frame(PAD_LB, 1400);
	frame(PAD_LB | PAD_DLEFT, 1450);
	CHECK(keys_are("r9"));	/* Word of Recall scroll */
}

/* One LB list can be turned off: its old binding comes back */
static void scrolls_list_can_be_turned_off(void)
{
	conf_set_string("Controller", "hot_lb_right", "0");
	conf_set_string("Controller", "hot_food", "0");
	pad_init();
	frame(PAD_LB, 1000);
	frame(PAD_LB | PAD_DRIGHT, 1050);
	CHECK(keys_are("E"));
	keys_clear();
	frame(PAD_LB, 1100);
	frame(PAD_LB | PAD_DLEFT, 1150);
	CHECK(keys_are("r9"));
}

/* #33: D-pad right is the quick escape: a tap reads Phase Door at once.
 * Before anything's been used from it, that's the @r1 scroll, as before
 * hot lists; after, the last escape used. */
static void escapes_tap_reads_phase_door(void)
{
	give(3, TV_SCROLL, 5, 2, "a Scroll of Phase Door");
	pad_hot_key_list = 5;
	pad_hot_command(PAD_KEY_HOTTAP);
	CHECK(keys_are("r1"));	/* Read @r1 */
	CHECK_INT(ran.calls, 0);

	pad_hot_note(CMD_READ, 3, -1, FALSE);	/* Read it once */
	keys_clear();
	pad_hot_command(PAD_KEY_HOTTAP);
	CHECK(keys_are(""));
	CHECK_INT(ran.calls, 1);
	CHECK_INT(ran.cmd, CMD_READ);
	CHECK_INT(ran.item, 3);
}

/* #33: the other D-pad lists fall back to their old buttons too: potions
 * to @q1, food to "eat"; spell lists open the browser */
static void taps_fall_back_to_old_buttons(void)
{
	pad_hot_key_list = 3;
	pad_hot_command(PAD_KEY_HOTTAP);
	CHECK(keys_are("q1"));
	keys_clear();
	pad_hot_key_list = 2;
	pad_hot_command(PAD_KEY_HOTTAP);
	CHECK(keys_are("E"));
	keys_clear();
	pad_hot_key_list = 4;	/* Scrolls: nothing to fall back to */
	pad_hot_command(PAD_KEY_HOTTAP);
	CHECK(keys_are(""));
}

/* #33: the escapes list only takes escape scrolls (Phase Door,
 * Teleportation, Deep Descent) and escape spells; any scroll goes on the
 * scrolls list */
static void escapes_list_takes_only_escapes(void)
{
	pad_hot_row rows[PAD_HOT_ROWS];
	int n;

	give(0, TV_MAGIC_BOOK, 0, 1, "a Magic for Beginners");
	give_spell(0, 0, "Magic Missile", 1, TRUE);
	give_spell(0, 1, "Phase Door", 2, TRUE);
	give(3, TV_SCROLL, 5, 2, "a Scroll of Phase Door");
	give(4, TV_SCROLL, 9, 1, "a Scroll of Identify");
	give(5, TV_SCROLL, 7, 1, "a Scroll of Teleportation");

	n = pad_hot_rows_browse(5, rows);
	CHECK_INT(n, 4);
	CHECK_STR(rows[0].e.name, "Scroll of Phase Door");
	CHECK_STR(rows[1].e.name, "Scroll of Teleportation");
	CHECK_STR(rows[2].e.name, "Phase Door");	/* The spell */
	CHECK(rows[3].more);

	n = pad_hot_rows_browse(4, rows);	/* Scrolls: all three */
	CHECK_INT(n, 4);

	/* Reading Identify is recent for scrolls, not escapes */
	pad_hot_note(CMD_READ, 4, -1, FALSE);
	CHECK_STR(pad_hot[4].recent.name, "Scroll of Identify");
	CHECK_INT(pad_hot[5].recent.kind, HOT_NONE);
	pad_hot_note(CMD_READ, 3, -1, FALSE);
	CHECK_STR(pad_hot[5].recent.name, "Scroll of Phase Door");

	/* The item menu offers pinning to the lists that take it */
	/* (Read, Identify — there's an Identify scroll — then pinning, Kill) */
	chosen_item = 4;
	pad_item_menu();
	CHECK_STR(menu_names[2], "Pin to Scrolls list (L>)");
	CHECK_STR(menu_names[3], "Kill (destroy)");
	chosen_item = 3;
	pad_item_menu();
	CHECK_STR(menu_names[2], "Pin to Scrolls list (L>)");
	CHECK_STR(menu_names[3], "Pin to Escapes list (D>)");
}

/* One list can be turned off on its own */
static void one_list_can_be_turned_off(void)
{
	conf_set_string("Controller", "hot_left", "0");
	pad_init();
	frame(PAD_DLEFT, 1000);
	CHECK(keys_are("q1"));
	keys_clear();
	frame(0, 1050);
	frame(PAD_DRIGHT, 1100);
	frame(0, 1150);
	CHECK(keys_are(K_TAP));
}

/* Once the list has gone (B, A, X), letting go of the button does nothing */
static void release_after_list_closed_does_nothing(void)
{
	frame(PAD_RT, 1000);
	frame(PAD_RT, 1300);
	CHECK(keys_are(K_HOT));
	pad_hot_closed();	/* The list closed itself */
	keys_clear();
	frame(0, 1400);
	CHECK(keys_are(""));
}

/* In a list: A uses, B cancels, Y pins, X opens the browser, the D-pad
 * moves and the right stick points */
static void list_buttons(void)
{
	pad_ctx = PAD_CTX_HOT;
	frame(PAD_A, 1000); frame(0, 1010);
	CHECK(keys_are(K_SELECT));
	keys_clear();
	frame(PAD_B, 1020); frame(0, 1030);
	CHECK(keys_are(K_ESC));
	keys_clear();
	frame(PAD_Y, 1040); frame(0, 1050);
	CHECK(keys_are(K_PIN));
	keys_clear();
	frame(PAD_X, 1060); frame(0, 1070);
	CHECK(keys_are(K_BROWSE));
	keys_clear();
	frame(PAD_DDOWN, 1080); frame(0, 1090);
	CHECK(keys_are(K_DOWN));
	keys_clear();
	frame(PAD_DUP, 1100); frame(0, 1110);
	CHECK(keys_are(K_UP));
	keys_clear();
	frame_sticks(0, 5, 6, 250, 1120);
	CHECK(keys_are(K_JUMP));
}

/* In the spell list, Y pins */
static void y_pins_in_spell_list(void)
{
	pad_ctx = PAD_CTX_SPELL;
	frame(PAD_Y, 1000);
	CHECK(keys_are(K_PIN));
}


/*** Hot lists: what goes in them ***/

/* Aimed spells become the attack list's most recent entry, others the
 * utility list's */
static void cast_spells_sorted_into_attack_and_utility(void)
{
	give_mage_kit();
	pad_hot_note(CMD_CAST, 0, 0, TRUE);	/* Magic Missile */
	CHECK_INT(pad_hot[HOT_RT].recent.kind, HOT_SPELL);
	CHECK_INT(pad_hot[HOT_RT].recent.spell, 0);
	CHECK_STR(pad_hot[HOT_RT].recent.name, "Magic Missile");
	CHECK_INT(pad_hot[HOT_RB].recent.kind, HOT_NONE);

	pad_hot_note(CMD_CAST, 0, 1, FALSE);	/* Detect Monsters */
	CHECK_INT(pad_hot[HOT_RB].recent.spell, 1);
	CHECK_INT(pad_hot[HOT_RT].recent.spell, 0);
}

/* A spell used from a list is that list's most recent, whatever it is */
static void cast_from_a_list_goes_to_that_list(void)
{
	give_mage_kit();
	pad_hot_source = 2;	/* The food list */
	pad_hot_note(CMD_CAST, 0, 2, FALSE);	/* Satisfy Hunger */
	pad_hot_source = -1;
	CHECK_INT(pad_hot[2].recent.kind, HOT_SPELL);
	CHECK_STR(pad_hot[2].recent.name, "Satisfy Hunger");
	CHECK_INT(pad_hot[HOT_RB].recent.kind, HOT_NONE);
}

/* Studying isn't casting */
static void studying_is_not_recorded(void)
{
	give_mage_kit();
	pad_hot_note(CMD_STUDY, 0, 3, FALSE);
	CHECK_INT(pad_hot[HOT_RT].recent.kind, HOT_NONE);
	CHECK_INT(pad_hot[HOT_RB].recent.kind, HOT_NONE);
}

/* Eating goes to the food list, quaffing to the potion list, reading to
 * neither */
static void items_go_to_the_list_for_their_command(void)
{
	give_mage_kit();
	give(3, TV_SCROLL, 5, 1, "a Scroll of Phase Door");
	pad_hot_note(CMD_EAT, 1, -1, FALSE);
	pad_hot_note(CMD_QUAFF, 2, -1, FALSE);
	pad_hot_note(CMD_READ, 3, -1, FALSE);
	CHECK_INT(pad_hot[2].recent.kind, HOT_ITEM);
	CHECK_STR(pad_hot[2].recent.name, "Ration of Food");
	CHECK_INT(pad_hot[2].recent.cmd, 'E');
	CHECK_INT(pad_hot[3].recent.kind, HOT_ITEM);
	CHECK_STR(pad_hot[3].recent.name, "Potion of Cure Light Wounds");
	CHECK_INT(pad_hot[HOT_RT].recent.kind, HOT_NONE);
	CHECK_INT(pad_hot[HOT_RB].recent.kind, HOT_NONE);
}

/* The list shows the most recent entry first, then the pins in order, then
 * "All spells...". A pinned spell that was also the last one cast is
 * listed twice. */
static void list_is_recent_then_pins_then_browse(void)
{
	pad_hot_row rows[PAD_HOT_ROWS];
	int n;

	give_mage_kit();
	pad_hot_pin_list = HOT_RT;
	pad_hot_pin_spell(0, 0);	/* Magic Missile */
	pad_hot_pin_spell(0, 1);	/* Detect Monsters */
	pad_hot_pin_list = -1;
	pad_hot_note(CMD_CAST, 0, 1, TRUE);	/* Detect Monsters, last */

	n = pad_hot_rows_list(HOT_RT, rows);
	CHECK_INT(n, 4);
	CHECK(rows[0].recent);
	CHECK_STR(rows[0].e.name, "Detect Monsters");
	CHECK_INT(rows[1].pin, 0);
	CHECK_STR(rows[1].e.name, "Magic Missile");
	CHECK_INT(rows[2].pin, 1);
	CHECK_STR(rows[2].e.name, "Detect Monsters");
	CHECK(rows[3].more);
}

/* With nothing used or pinned yet, the list is just "All spells..." */
static void empty_list_offers_browser(void)
{
	pad_hot_row rows[PAD_HOT_ROWS];
	CHECK_INT(pad_hot_rows_list(HOT_RB, rows), 1);
	CHECK(rows[0].more);
}

/* Y pins, Y again unpins; the others close up */
static void pin_toggles_and_keeps_order(void)
{
	give_mage_kit();
	pad_hot_pin_list = HOT_RB;
	pad_hot_pin_spell(0, 0);
	pad_hot_pin_spell(0, 1);
	pad_hot_pin_spell(0, 2);
	CHECK_INT(pad_hot[HOT_RB].npins, 3);
	CHECK(pad_hot_spell_pinned(0, 1));
	CHECK_STR(last_msg, "Pinned Satisfy Hunger to Utility spells (3/6).");

	pad_hot_pin_spell(0, 1);
	CHECK_INT(pad_hot[HOT_RB].npins, 2);
	CHECK(!pad_hot_spell_pinned(0, 1));
	CHECK_STR(pad_hot[HOT_RB].pin[0].name, "Magic Missile");
	CHECK_STR(pad_hot[HOT_RB].pin[1].name, "Satisfy Hunger");
	CHECK_STR(last_msg, "Unpinned Detect Monsters from Utility spells.");
}

/* A list holds at most 6 pins */
static void list_holds_six_pins(void)
{
	int s;
	give(0, TV_MAGIC_BOOK, 0, 1, "a Magic for Beginners");
	for (s = 0; s < 7; s++) give_spell(0, s, format("Spell %d", s), 1, TRUE);
	pad_hot_pin_list = HOT_RT;
	for (s = 0; s < 7; s++) pad_hot_pin_spell(0, s);
	CHECK_INT(pad_hot[HOT_RT].npins, PAD_HOT_PINS);
	CHECK_INT(PAD_HOT_PINS, 6);
	CHECK(!pad_hot_spell_pinned(0, 6));
	CHECK_STR(last_msg, "Attack spells is full (6). Unpin one first.");
}

/* Pins only go to the list whose browser is open */
static void pins_need_a_browser(void)
{
	give_mage_kit();
	pad_hot_pin_list = -1;
	pad_hot_pin_spell(0, 0);
	CHECK_INT(pad_hot[HOT_RT].npins + pad_hot[HOT_RB].npins, 0);
	CHECK(!pad_hot_spell_pinned(0, 0));
}

/* Pins and the most recent entries are saved per character, and come back */
static void pins_are_saved_per_character(void)
{
	give_mage_kit();
	pad_hot_pin_list = HOT_RT;
	pad_hot_pin_spell(0, 0);
	pad_hot_pin_list = -1;
	pad_hot_note(CMD_EAT, 1, -1, FALSE);
	CHECK(conf_saves > 0);
	CHECK_STR(conf_get_string("Hotlist-Tester", "rt1", ""), "S 90 0 0 109 Magic Missile|Magic for Beginners");
	CHECK_STR(conf_get_string("Hotlist-Tester", "food_last", ""), "I 80 35 0 69 Ration of Food");

	/* Forget, then load again */
	WIPE(&pad_hot[HOT_RT].pin[0], pad_hot_entry);
	pad_hot[HOT_RT].npins = 0;
	WIPE(&pad_hot[2].recent, pad_hot_entry);
	pad_hot_loaded = FALSE;
	pad_hot_ensure();
	CHECK_INT(pad_hot[HOT_RT].npins, 1);
	CHECK_STR(pad_hot[HOT_RT].pin[0].name, "Magic Missile");
	CHECK_STR(pad_hot[2].recent.name, "Ration of Food");

	/* Someone else's character has its own lists */
	my_strcpy(nick, "Other", sizeof(nick));
	pad_hot_ensure();
	CHECK_INT(pad_hot[HOT_RT].npins, 0);
	CHECK_INT(pad_hot[2].recent.kind, HOT_NONE);
}

/* Saved entries read back exactly, names with spaces included */
static void saved_entries_read_back(void)
{
	pad_hot_entry a, b;
	char buf[100];

	WIPE(&a, pad_hot_entry);
	a.kind = HOT_SPELL;
	a.tval = 91;
	a.sval = 2;
	a.spell = SPELL_PROJECTED + 3;
	a.cmd = 'p';
	my_strcpy(a.name, "Heal Other Player", sizeof(a.name));
	pad_hot_entry_str(&a, buf, sizeof(buf));
	pad_hot_entry_parse(buf, &b);
	CHECK(pad_hot_same(&a, &b));
	CHECK_STR(b.name, "Heal Other Player");

	pad_hot_entry_parse("", &b);
	CHECK_INT(b.kind, HOT_NONE);
	pad_hot_entry_parse("junk", &b);
	CHECK_INT(b.kind, HOT_NONE);
}

/* Spells are found by book kind, so moving the book doesn't matter */
/* #37: two books of the same type whose "sval" matches (the client's sval
 * is really the item's colour): pinning spell 3 of one doesn't pin spell
 * 3 of the other, and the pin finds the right book */
static void pins_tell_same_coloured_books_apart(void)
{
	pad_hot_entry e;

	give(0, TV_PRAYER_BOOK, 7, 1, "a Beginners Handbook");
	give_spell(0, 0, "Detect Evil", 1, TRUE);
	give_spell(0, 1, "Cure Light Wounds", 1, TRUE);
	give_spell(0, 2, "Bless", 1, TRUE);
	give(1, TV_PRAYER_BOOK, 7, 1, "a Words of Wisdom");
	give_spell(1, 0, "Confuse Monster", 3, TRUE);
	give_spell(1, 1, "Scare Monster", 3, TRUE);
	give_spell(1, 2, "Portal", 4, TRUE);

	pad_hot_pin_list = HOT_RB;
	pad_hot_pin_spell(1, 2);	/* Portal, in Words of Wisdom */
	CHECK(pad_hot_spell_pinned(1, 2));
	CHECK(!pad_hot_spell_pinned(0, 2));	/* Not Bless */
	CHECK_INT(pad_hot[HOT_RB].npins, 1);
	CHECK_STR(pad_hot[HOT_RB].pin[0].name, "Portal");
	CHECK_STR(pad_hot[HOT_RB].pin[0].book, "Words of Wisdom");
	CHECK_INT(pad_hot_find_book(&pad_hot[HOT_RB].pin[0]), 1);

	/* Pinning Bless too gives two pins, not an unpin */
	pad_hot_pin_spell(0, 2);
	CHECK_INT(pad_hot[HOT_RB].npins, 2);
	CHECK_STR(pad_hot[HOT_RB].pin[1].name, "Bless");

	/* The books swap places: each pin still finds its own book */
	{
		object_type t = inventory[0];
		char n1[80], n2[80];
		inventory[0] = inventory[1];
		inventory[1] = t;
		my_strcpy(n1, test_names_one[0], 80);
		my_strcpy(n2, test_names_one[1], 80);
		my_strcpy(test_names_one[0], n2, 80);
		my_strcpy(test_names_one[1], n1, 80);
	}
	CHECK_INT(pad_hot_find_book(&pad_hot[HOT_RB].pin[0]), 0);	/* Words, now first */
	CHECK_INT(pad_hot_find_book(&pad_hot[HOT_RB].pin[1]), 1);

	/* Saved with the book's name */
	CHECK_STR(conf_get_string("Hotlist-Tester", "rb1", ""), "S 91 7 2 109 Portal|Words of Wisdom");
	pad_hot_entry_parse("S 91 7 2 109 Portal|Words of Wisdom", &e);
	CHECK_STR(e.book, "Words of Wisdom");
	CHECK_STR(e.name, "Portal");
}

/* #37: items of the same type and colour but different names are
 * different (two potions sharing a colour) */
static void items_tell_same_coloured_kinds_apart(void)
{
	pad_hot_row rows[PAD_HOT_ROWS];
	pad_hot_entry e;

	give(2, TV_POTION, 4, 2, "a Potion of Cure Light Wounds");
	give(3, TV_POTION, 4, 1, "a Potion of Speed");
	CHECK_INT(pad_hot_rows_browse(3, rows), 2);	/* Two rows, not one */
	CHECK(pad_hot_make_item(&e, 'q', 3));
	CHECK_INT(pad_hot_find_item(&e, NULL), 3);
	CHECK_STR(e.name, "Potion of Speed");
}

/* #37: pins saved before book names (no "|book") still load and match by
 * type and colour */
static void old_saved_pins_still_match(void)
{
	pad_hot_entry e;
	give_mage_kit();
	pad_hot_entry_parse("S 90 0 0 109 Magic Missile", &e);
	CHECK_STR(e.book, "");
	CHECK_INT(pad_hot_find_book(&e), 0);
}

static void spells_follow_their_book(void)
{
	pad_hot_entry e;
	give_mage_kit();
	CHECK(pad_hot_make_spell(&e, 0, 0));

	/* The book moves to slot 5 */
	move_item(0, 5);
	CHECK_INT(pad_hot_find_book(&e), 5);
}

/* Items are found by kind, counting every stack */
static void items_are_found_by_kind(void)
{
	pad_hot_entry e;
	int count;
	char name[40], info[16];

	give_mage_kit();
	give(6, TV_FOOD, 35, 4, "a Ration of Food");
	CHECK(pad_hot_make_item(&e, 'E', 1));
	CHECK_INT(pad_hot_find_item(&e, &count), 1);
	CHECK_INT(count, 7);
	CHECK(pad_hot_describe(&e, name, sizeof(name), info, sizeof(info)));
	CHECK_STR(info, "x7");
}

/* Entries that can't be used now are shown as such: no book, not learned,
 * not enough mana, none left */
static void unusable_entries_are_marked(void)
{
	pad_hot_entry e;
	char name[40], info[16];

	give_mage_kit();
	CHECK(pad_hot_make_spell(&e, 0, 0));
	CHECK(pad_hot_describe(&e, name, sizeof(name), info, sizeof(info)));
	CHECK_STR(info, "1sp");

	CHECK(pad_hot_make_spell(&e, 0, 3));	/* Not learned */
	CHECK(!pad_hot_describe(&e, name, sizeof(name), info, sizeof(info)));
	CHECK_STR(info, "unknown");

	p_ptr->csp = 4;
	CHECK(pad_hot_make_spell(&e, 0, 2));	/* 5 mana */
	CHECK(!pad_hot_describe(&e, name, sizeof(name), info, sizeof(info)));
	CHECK_STR(info, "5sp");

	WIPE(&inventory[0], object_type);	/* Book gone */
	CHECK(!pad_hot_describe(&e, name, sizeof(name), info, sizeof(info)));
	CHECK_STR(info, "no book");
	CHECK_STR(name, "Satisfy Hunger");

	CHECK(pad_hot_make_item(&e, 'q', 2));
	WIPE(&inventory[2], object_type);
	CHECK(!pad_hot_describe(&e, name, sizeof(name), info, sizeof(info)));
	CHECK_STR(info, "none");
}


/*** Hot lists: using entries ***/

/* A spell from a list is cast with its book and spell already chosen, and
 * aimed at the closest monster */
static void using_a_spell_casts_it_with_auto_aim(void)
{
	pad_hot_entry e;
	give_mage_kit();
	pad_hot_make_spell(&e, 0, 0);
	pad_hot_use(HOT_RT, &e);
	CHECK_INT(ran.calls, 1);
	CHECK_INT(ran.cmd, CMD_CAST);
	CHECK_INT(ran.item, 0);
	CHECK_INT(ran.spell, 0);
	CHECK(ran.auto_aim);
	CHECK_INT(ran.source, HOT_RT);

	/* And everything is back to normal afterwards */
	CHECK_INT(pad_preselect_item, PAD_NO_ITEM);
	CHECK_INT(spellcasting_spell, -1);
	CHECK(!pad_auto_aim);
	CHECK_INT(pad_hot_source, -1);
}

/* #44: an aimed spell that doesn't hurt (Stone to Mud) asks for the
 * direction even from a list; attack spells still auto-aim */
static void utility_spells_ask_for_a_direction(void)
{
	pad_hot_entry e;
	give_mage_kit();
	give_spell(0, 4, "Stone to Mud", 5, TRUE);
	pad_hot_make_spell(&e, 0, 4);
	pad_hot_use(HOT_RB, &e);
	CHECK_INT(ran.calls, 1);
	CHECK_INT(ran.spell, 4);
	CHECK(!ran.auto_aim);

	pad_hot_make_spell(&e, 0, 0);	/* Magic Missile */
	pad_hot_use(HOT_RB, &e);
	CHECK(ran.auto_aim);
}

/* #43: which aimed spells attack, from the spell list line. Casting one of
 * the others outside the lists files it under utility (RB), not attack
 * (RT), and it doesn't become the spell cast again (c-cmd.c) */
static void utility_spells_are_not_attacks(void)
{
	give_spell(0, 0, "Magic Missile", 1, TRUE);
	CHECK(pad_spell_attacks(spell_info[0][0]));
	CHECK(pad_spell_attacks("  b) Lightning Bolt              5    6  25%"));
	CHECK(pad_spell_attacks("  c) Orb of Draining             9    7  25%"));
	CHECK(!pad_spell_attacks("  d) Stone to Mud               10    5  25%"));
	CHECK(!pad_spell_attacks("  e) Teleport Other             20   12  25%"));
	CHECK(!pad_spell_attacks("  f) Spear of Light             15    6  25%"));
	CHECK(!pad_spell_attacks("  g) Confuse Monster             5    3  25%"));
	CHECK(!pad_spell_attacks("  h) Sleep Monster               5    3  25%"));
	CHECK(!pad_spell_attacks(""));

	/* As c-cmd.c reports a free cast: Stone to Mud goes to RB's recent */
	give_mage_kit();
	give_spell(0, 4, "Stone to Mud", 5, TRUE);
	pad_hot_note(CMD_CAST, 0, 0, pad_spell_attacks(spell_info[0][0]));
	pad_hot_note(CMD_CAST, 0, 4, pad_spell_attacks(spell_info[0][4]));
	CHECK_INT(pad_hot[HOT_RT].recent.spell, 0);	/* Still Magic Missile */
	CHECK_INT(pad_hot[HOT_RB].recent.spell, 4);
}

/* A spell cast on an ally still asks which ally */
static void spell_on_ally_still_asks(void)
{
	pad_hot_entry e;
	give_mage_kit();
	pad_hot_make_spell(&e, 0, SPELL_PROJECTED + 1);
	pad_hot_use(HOT_RB, &e);
	CHECK_INT(ran.calls, 1);
	CHECK_INT(ran.spell, SPELL_PROJECTED + 1);
	CHECK(!ran.auto_aim);
}

/* Spells that can't be cast say why, and nothing is sent */
static void unusable_spell_says_why(void)
{
	pad_hot_entry e;
	give_mage_kit();
	pad_hot_make_spell(&e, 0, 3);
	pad_hot_use(HOT_RT, &e);
	CHECK_INT(ran.calls, 0);
	CHECK_STR(last_msg, "You can't cast Lightning Bolt.");

	pad_hot_make_spell(&e, 0, 0);
	WIPE(&inventory[0], object_type);
	pad_hot_use(HOT_RT, &e);
	CHECK_INT(ran.calls, 0);
	CHECK_STR(last_msg, "You don't have the book for Magic Missile.");
}

/* Items are used from wherever they are now */
static void using_an_item_finds_it(void)
{
	pad_hot_entry e;
	give_mage_kit();
	pad_hot_make_item(&e, 'E', 1);
	move_item(1, 4);
	pad_hot_use(2, &e);
	CHECK_INT(ran.calls, 1);
	CHECK_INT(ran.cmd, CMD_EAT);
	CHECK_INT(ran.item, 4);
	CHECK(!ran.auto_aim);

	WIPE(&inventory[4], object_type);
	pad_hot_use(2, &e);
	CHECK_INT(ran.calls, 1);
	CHECK_STR(last_msg, "You have no Ration of Food.");
}

/* Tap: the most recent entry */
static void tap_uses_recent(void)
{
	give_mage_kit();
	pad_hot_note(CMD_CAST, 0, 0, TRUE);
	pad_hot_key_list = HOT_RT;
	pad_hot_command(PAD_KEY_HOTTAP);
	CHECK_INT(ran.calls, 1);
	CHECK_INT(ran.spell, 0);
	CHECK(ran.auto_aim);
}

/* Tap with nothing used yet: the spell browser, where Y pins to that list */
static void tap_with_nothing_recent_opens_browser(void)
{
	give_mage_kit();
	pad_hot_key_list = HOT_RB;
	pad_hot_command(PAD_KEY_HOTTAP);
	CHECK_INT(ran.calls, 1);
	CHECK_INT(ran.cmd, CMD_CAST);
	CHECK_INT(ran.spell, -1);	/* The player chooses */
	CHECK_INT(ran.pin_list, HOT_RB);
	CHECK_INT(ran.source, HOT_RB);
	CHECK_INT(pad_hot_pin_list, -1);	/* Only while browsing */
}

/* Held list: D-pad down + A uses the second row */
static void held_list_choose_and_use(void)
{
	char script[3] = { PAD_KEY_DOWN, PAD_KEY_SELECT, 0 };
	give_mage_kit();
	pad_hot_pin_list = HOT_RT;
	pad_hot_pin_spell(0, 1);
	pad_hot_pin_list = -1;
	pad_hot_note(CMD_CAST, 0, 0, TRUE);

	pad_hot_state = HOT_OPEN;
	pad_hot_key_list = HOT_RT;
	inkey_script(script);
	pad_hot_command(PAD_KEY_HOT);
	CHECK_INT(ran.calls, 1);
	CHECK_INT(ran.spell, 1);
	CHECK_INT(pad_hot_state, HOT_DONE);	/* Letting go now does nothing */
}

/* Held list: the right stick points at a row */
static void held_list_right_stick_points(void)
{
	char script[3] = { PAD_KEY_JUMP, PAD_KEY_SELECT, 0 };
	give_mage_kit();
	pad_hot_pin_list = HOT_RT;
	pad_hot_pin_spell(0, 0);
	pad_hot_pin_spell(0, 1);
	pad_hot_pin_spell(0, 2);
	pad_hot_pin_list = -1;	/* Rows: 3 pins + "All spells" */

	pad_jump_frac = 500;	/* Stick down: halfway */
	pad_hot_key_list = HOT_RT;
	inkey_script(script);
	pad_hot_command(PAD_KEY_HOT);
	CHECK_INT(ran.calls, 1);
	CHECK_INT(ran.spell, 2);
}

/* Held list: B cancels */
static void held_list_cancel(void)
{
	give_mage_kit();
	pad_hot_note(CMD_CAST, 0, 0, TRUE);
	pad_hot_key_list = HOT_RT;
	inkey_script(K_ESC);
	pad_hot_command(PAD_KEY_HOT);
	CHECK_INT(ran.calls, 0);
}

/* Held list: Y on the "last" row pins it; Y on a pin unpins it */
static void held_list_y_pins_and_unpins(void)
{
	char pin_then_cancel[3] = { PAD_KEY_PIN, ESCAPE, 0 };
	char down_pin_cancel[4] = { PAD_KEY_DOWN, PAD_KEY_PIN, ESCAPE, 0 };
	give_mage_kit();
	pad_hot_note(CMD_CAST, 0, 0, TRUE);
	pad_hot_key_list = HOT_RT;

	inkey_script(pin_then_cancel);
	pad_hot_command(PAD_KEY_HOT);
	CHECK_INT(pad_hot[HOT_RT].npins, 1);
	CHECK_INT(ran.calls, 0);

	inkey_script(down_pin_cancel);
	pad_hot_command(PAD_KEY_HOT);
	CHECK_INT(pad_hot[HOT_RT].npins, 0);
}

/* Held list: X, or the last row, opens the browser */
static void held_list_x_or_last_row_browses(void)
{
	char last_row[3] = { PAD_KEY_UP, PAD_KEY_SELECT, 0 };
	pad_hot_key_list = HOT_RT;
	inkey_script(K_BROWSE);
	pad_hot_command(PAD_KEY_HOT);
	CHECK_INT(ran.calls, 1);
	CHECK_INT(ran.pin_list, HOT_RT);

	inkey_script(last_row);
	pad_hot_command(PAD_KEY_HOT);
	CHECK_INT(ran.calls, 2);
	CHECK_INT(ran.pin_list, HOT_RT);
}

/* #27: each row's key matches its label: 0 = the most recent entry,
 * 1-6 = pin 1-6, x = "All spells..." (the number keys used to be off by one) */
static void hot_list_keys_match_labels(void)
{
	pad_hot_row rows[PAD_HOT_ROWS];
	int n;

	give_mage_kit();
	pad_hot_pin_list = HOT_RT;
	pad_hot_pin_spell(0, 0);	/* Pin 1: Magic Missile */
	pad_hot_pin_spell(0, 1);	/* Pin 2: Detect Monsters */
	pad_hot_pin_list = -1;
	pad_hot_note(CMD_CAST, 0, 2, TRUE);	/* Last: Satisfy Hunger */

	n = pad_hot_rows_list(HOT_RT, rows);
	CHECK_INT(n, 4);
	CHECK_INT(pad_hot_row_key(rows, 0, FALSE), '0');
	CHECK_INT(pad_hot_row_key(rows, 1, FALSE), '1');
	CHECK_INT(pad_hot_row_key(rows, 2, FALSE), '2');
	CHECK_INT(pad_hot_row_key(rows, 3, FALSE), 'x');

	/* Typing 2 uses pin 2 */
	pad_hot_key_list = HOT_RT;
	inkey_script("2");
	pad_hot_command(PAD_KEY_HOT);
	CHECK_INT(ran.calls, 1);
	CHECK_INT(ran.spell, 1);

	/* 0 uses the most recent one */
	inkey_script("0");
	pad_hot_command(PAD_KEY_HOT);
	CHECK_INT(ran.calls, 2);
	CHECK_INT(ran.spell, 2);

	/* x opens the spell browser */
	inkey_script("x");
	pad_hot_command(PAD_KEY_HOT);
	CHECK_INT(ran.calls, 3);
	CHECK_INT(ran.spell, -1);
	CHECK_INT(ran.pin_list, HOT_RT);

	/* y pins the row under the cursor (the most recent one) */
	inkey_script("y\033");
	pad_hot_command(PAD_KEY_HOT);
	CHECK_INT(pad_hot[HOT_RT].npins, 3);
	CHECK_INT(ran.calls, 3);
}

/* #27: browser rows have letters (not x or y); x is "Other spells..." */
static void browser_rows_have_letters(void)
{
	pad_hot_row rows[PAD_HOT_ROWS];
	int n;

	give_mage_kit();
	give(6, TV_FOOD, 3, 1, "a Slime Mold");
	n = pad_hot_rows_browse(2, rows);	/* Ration, Slime Mold, Satisfy Hunger, Other */
	CHECK_INT(n, 4);
	CHECK_INT(pad_hot_row_key(rows, 0, TRUE), 'a');
	CHECK_INT(pad_hot_row_key(rows, 1, TRUE), 'b');
	CHECK_INT(pad_hot_row_key(rows, 2, TRUE), 'c');
	CHECK_INT(pad_hot_row_key(rows, 3, TRUE), 'x');

	pad_hot_key_list = 2;
	inkey_script("b");	/* Eat the slime mold */
	pad_hot_command(PAD_KEY_HOTBROWSE);
	CHECK_INT(ran.calls, 1);
	CHECK_INT(ran.cmd, CMD_EAT);
	CHECK_INT(ran.item, 6);

	inkey_script("x");	/* Other spells */
	pad_hot_command(PAD_KEY_HOTBROWSE);
	CHECK_INT(ran.calls, 2);
	CHECK_INT(ran.cmd, CMD_CAST);
	CHECK_INT(ran.pin_list, 2);
}

/* #27: browsers with many rows skip x and y in their letters */
static void browser_letters_skip_x_and_y(void)
{
	pad_hot_row rows[30];
	int i;

	for (i = 0; i < 30; i++) { WIPE(&rows[i], pad_hot_row); rows[i].pin = -1; }
	CHECK_INT(pad_hot_row_key(rows, 22, TRUE), 'w');
	CHECK_INT(pad_hot_row_key(rows, 23, TRUE), 'z');
	CHECK_INT(pad_hot_row_key(rows, 24, TRUE), 'A');
}

/* #30: a light rumble when something is pinned or unpinned, a longer one
 * when an entry can't be used (or the list is full) */
static void rumble_on_pin_and_refusal(void)
{
	pad_hot_entry e;
	int s;

	give_mage_kit();
	pad_hot_pin_list = HOT_RT;
	pad_hot_pin_spell(0, 0);
	CHECK_INT(buzzes, 1);
	CHECK_INT(last_buzz, 20000);
	pad_hot_pin_spell(0, 0);	/* Unpin */
	CHECK_INT(buzzes, 2);
	CHECK_INT(last_buzz, 20000);

	pad_hot_make_spell(&e, 0, 3);	/* Not learned */
	pad_hot_use(HOT_RT, &e);
	CHECK_INT(buzzes, 3);
	CHECK_INT(last_buzz, 45000);

	for (s = 0; s < 7; s++) give_spell(0, s, format("Spell %d", s), 1, TRUE);
	for (s = 0; s < 6; s++) pad_hot_pin_spell(0, s);
	buzzes = 0;
	pad_hot_pin_spell(0, 6);	/* Full */
	CHECK_INT(buzzes, 1);
	CHECK_INT(last_buzz, 45000);
}

/* #31: the sidebar shows what a tap of each button will use, below the
 * sidebar's own lines, when the window is tall enough and a controller is
 * in use; unusable entries are greyed */
static void sidebar_shows_what_taps_use(void)
{
	give_mage_kit();
	pad_hot_note(CMD_CAST, 0, 0, TRUE);	/* RT: Magic Missile */
	pad_hot_note(CMD_EAT, 1, -1, FALSE);	/* D>: Ration of Food */
	test_term.hgt = 54;

	/* Not with the keyboard only */
	pad_hot_redraw_strip(TRUE);
	CHECK_STR(screen_rows[PAD_STRIP_ROW], "");

	pad_used = TRUE;
	pad_hot_redraw_strip(TRUE);
	CHECK_STR(screen_rows[24], "RT Magic Mis");
	CHECK_STR(screen_rows[25], "RB -        ");
	CHECK_STR(screen_rows[26], "D> -        ");	/* Escapes */
	CHECK_STR(screen_rows[27], "D< -        ");	/* Potions */
	CHECK_STR(screen_rows[28], "L> -        ");	/* Scrolls */
	CHECK_STR(screen_rows[29], "L< Ration of");	/* Food */
	CHECK_INT(screen_attr[24], TERM_WHITE);

	/* Unusable: greyed */
	WIPE(&inventory[0], object_type);
	pad_hot_redraw_strip(TRUE);
	CHECK_INT(screen_attr[24], TERM_L_DARK);
}

/* #31: it's only redrawn when it changed or the screen was redrawn, and
 * never over a menu or on a short window */
static void sidebar_redraws_only_when_needed(void)
{
	give_mage_kit();
	pad_used = TRUE;
	test_term.hgt = 54;
	pad_hot_redraw_strip(TRUE);

	memset(screen_rows, 0, sizeof(screen_rows));
	pad_hot_redraw_strip(FALSE);	/* Nothing changed */
	CHECK_STR(screen_rows[24], "");

	pad_hot_note(CMD_CAST, 0, 1, FALSE);	/* RB changes */
	pad_hot_redraw_strip(FALSE);
	CHECK_STR(screen_rows[25], "RB Detect Mo");

	memset(screen_rows, 0, sizeof(screen_rows));
	section_icky_row = 30;	/* A menu covers the sidebar */
	pad_hot_redraw_strip(TRUE);
	CHECK_STR(screen_rows[24], "");
	section_icky_row = 0;

	test_term.hgt = 24;	/* No room */
	pad_hot_redraw_strip(TRUE);
	CHECK_STR(screen_rows[24], "");
}

/* The food browser lists the food you carry (one row per kind), then known
 * spells with "Hunger" in the name, then "Other spells..." */
static void food_browser_lists_food_then_spells(void)
{
	pad_hot_row rows[PAD_HOT_ROWS];
	int n;

	give_mage_kit();
	give(5, TV_FOOD, 35, 2, "a Ration of Food");	/* A second stack */
	give(6, TV_FOOD, 3, 1, "a Slime Mold");
	n = pad_hot_rows_browse(2, rows);
	CHECK_INT(n, 4);
	CHECK_STR(rows[0].e.name, "Ration of Food");
	CHECK_STR(rows[1].e.name, "Slime Mold");
	CHECK_INT(rows[2].e.kind, HOT_SPELL);
	CHECK_STR(rows[2].e.name, "Satisfy Hunger");
	CHECK(rows[3].more);
}

/* The potion browser offers Cure/Heal spells; none known, none listed */
static void potion_browser_lists_potions(void)
{
	pad_hot_row rows[PAD_HOT_ROWS];
	int n;

	give_mage_kit();
	n = pad_hot_rows_browse(3, rows);
	CHECK_INT(n, 2);
	CHECK_STR(rows[0].e.name, "Potion of Cure Light Wounds");
	CHECK(rows[1].more);
}

/* Classes without spellbooks get no "Other spells..." row */
static void no_books_no_spell_row(void)
{
	pad_hot_row rows[PAD_HOT_ROWS];
	give(1, TV_FOOD, 35, 3, "a Ration of Food");
	CHECK_INT(pad_hot_rows_browse(2, rows), 1);
	CHECK(!rows[0].more);
}

/* Food browser: Y pins, A eats */
static void food_browser_pin_and_use(void)
{
	char pin_then_use[3] = { PAD_KEY_PIN, PAD_KEY_SELECT, 0 };
	give_mage_kit();
	pad_hot_key_list = 2;
	inkey_script(pin_then_use);
	pad_hot_command(PAD_KEY_HOTBROWSE);
	CHECK_INT(pad_hot[2].npins, 1);
	CHECK_STR(pad_hot[2].pin[0].name, "Ration of Food");
	CHECK_INT(ran.calls, 1);
	CHECK_INT(ran.cmd, CMD_EAT);
	CHECK_INT(ran.item, 1);
}

/* The food and potion commands can be changed in the config file */
static void item_list_commands_are_configurable(void)
{
	conf_set_string("Controller", "hot_left_cmd", "r");
	conf_set_string("Controller", "hot_left_spells", "Light");
	pad_init();
	CHECK_INT(pad_hot[3].item_cmd, 'r');
	CHECK_STR(pad_hot[3].words, "Light");
}


/*** Earlier controller fixes (BUGS.md #5-#9) ***/

/* #6: Y in a quantity prompt enters the maximum */
static void quantity_y_enters_maximum(void)
{
	pad_ctx = PAD_CTX_QTY;
	frame(PAD_Y, 1000);
	CHECK(keys_are("\010\010\010\010\010\010\010\010a\r"));
}

/* #7: the right stick points into a list by angle, clockwise from the top */
static void right_stick_points_by_angle(void)
{
	pad_jump_frac = 0;
	CHECK_INT(pad_jump_index(20), 0);	/* Up: first */
	pad_jump_frac = 250;
	CHECK_INT(pad_jump_index(20), 5);	/* Right: 25% */
	pad_jump_frac = 500;
	CHECK_INT(pad_jump_index(20), 10);	/* Down: 50% */
	pad_jump_frac = 750;
	CHECK_INT(pad_jump_index(20), 15);	/* Left: 75% */
	pad_jump_frac = 999;
	CHECK_INT(pad_jump_index(20), 19);
	CHECK_INT(pad_jump_index(0), 0);
}

/* #9: the first push of the right stick in a list jumps at once; tiny
 * wobbles after that don't */
static void right_stick_first_push_jumps(void)
{
	pad_ctx = PAD_CTX_ITEM;
	frame_sticks(0, 5, 6, 250, 1000);
	CHECK(keys_are(K_JUMP));
	keys_clear();
	frame_sticks(0, 5, 6, 255, 1010);
	CHECK(keys_are(""));
	frame_sticks(0, 5, 2, 500, 1020);
	CHECK(keys_are(K_JUMP));
}

/* #8: item actions are listed main use first, housekeeping last */
static void item_actions_sorted_by_use(void)
{
	CHECK(pad_action_rank('m') < pad_action_rank('q'));
	CHECK(pad_action_rank('q') < pad_action_rank('r'));
	CHECK(pad_action_rank('r') < pad_action_rank('E'));
	CHECK(pad_action_rank('w') < pad_action_rank('G'));	/* Study after uses */
	CHECK(pad_action_rank('G') < pad_action_rank('x'));	/* Then other actions */
	CHECK(pad_action_rank('x') < pad_action_rank('I'));	/* Inspect... */
	CHECK(pad_action_rank('I') < pad_action_rank('d'));
	CHECK(pad_action_rank('d') < pad_action_rank('k'));	/* ...Kill last */
}

/* #1, #2, #4, #8: the item menu offers only what applies to the item, with
 * spell commands only for your own class's books, and calls destroy "Kill" */
static void item_menu_offers_what_applies(void)
{
	give_mage_kit();
	conf_set_string("Controller", "hot_lists", "0");	/* Just the commands */
	pad_init();

	chosen_item = 1;	/* The food */
	pad_item_menu();
	CHECK_INT(menu_count, 2);
	CHECK_STR(menu_names[0], "Eat");
	CHECK_STR(menu_names[1], "Kill (destroy)");

	chosen_item = 0;	/* The magic book: cast, study (not pray) */
	pad_item_menu();
	CHECK_INT(menu_count, 3);
	CHECK_STR(menu_names[0], "Cast a spell");
	CHECK_STR(menu_names[1], "Study a book");
	CHECK_STR(menu_names[2], "Kill (destroy)");
}

/* #26: each item action has a key in front of it, the game's own command
 * key where there is one, so the keyboard can pick it */
static void item_menu_actions_have_command_keys(void)
{
	give_mage_kit();
	conf_set_string("Controller", "hot_lists", "0");
	pad_init();

	chosen_item = 1;	/* Food: Eat (E), Kill (k) */
	pad_item_menu();
	CHECK_STR(menu_keys, "Ek");

	chosen_item = 2;	/* Potion: Quaff (q), Kill (k) */
	pad_item_menu();
	CHECK_STR(menu_keys, "qk");

	chosen_item = 0;	/* Book: Cast (m), Study (G), Kill (k) */
	pad_item_menu();
	CHECK_STR(menu_keys, "mGk");

	/* Pressing the key runs that action, with the item already chosen */
	chosen_item = 1;
	menu_choose = 'E';
	pad_item_menu();
	CHECK_INT(ran.calls, 1);
	CHECK_INT(ran.cmd, CMD_EAT);
	CHECK_INT(ran.item, 1);
}

/* #26: menu keys: preferred where free and allowed, else spare letters;
 * never digits (they move the cursor) */
static void menu_keys_prefer_command_keys(void)
{
	char keys[8];

	pad_menu_keys(keys, "Ek", 2);
	CHECK_STR(keys, "Ek");
	pad_menu_keys(keys, "kk", 2);	/* Clash: the second gets a spare */
	CHECK_STR(keys, "ka");
	pad_menu_keys(keys, "a1 ", 3);	/* Digit and space aren't allowed */
	CHECK_STR(keys, "abc");
	pad_menu_keys(keys, NULL, 3);	/* No preference: a, b, c */
	CHECK_STR(keys, "abc");
	pad_menu_keys(keys, "ba", 3);	/* Spares skip taken letters */
	CHECK_STR(keys, "bac");
}

/* #26: the Identify picker has keys too */
static void identify_picker_has_keys(void)
{
	give(0, TV_MAGIC_BOOK, 1, 1, "a Conjurings and Tricks");
	give_spell(0, 0, "Identify", 5, TRUE);
	spell_flag[0] |= PY_SPELL_ITEM;
	give(3, TV_SCROLL, 9, 2, "a Scroll of Identify");
	give(4, TV_SWORD, 1, 1, "a Dagger");
	pad_identify(4);
	CHECK_INT(menu_count, 2);
	CHECK_STR(menu_keys, "ab");
}

/* #28: the item menu can pin food, potions and scrolls to their lists,
 * and pick spells from a book to pin; pinning comes after the item's
 * uses and before housekeeping */
static void item_menu_offers_pinning(void)
{
	give_mage_kit();
	give(3, TV_SCROLL, 5, 1, "a Scroll of Phase Door");

	chosen_item = 1;	/* Food */
	pad_item_menu();
	CHECK_INT(menu_count, 3);
	CHECK_STR(menu_names[0], "Eat");
	CHECK_STR(menu_names[1], "Pin to Food list (L<)");
	CHECK_STR(menu_names[2], "Kill (destroy)");
	CHECK_STR(menu_keys, "E+k");

	chosen_item = 3;	/* Scroll */
	pad_item_menu();
	CHECK_STR(menu_names[1], "Pin to Scrolls list (L>)");

	chosen_item = 0;	/* Book */
	pad_item_menu();
	CHECK_INT(menu_count, 5);
	CHECK_STR(menu_names[2], "Pin spells: Attack spells (RT)");
	CHECK_STR(menu_names[3], "Pin spells: Utility spells (RB)");
	CHECK_STR(menu_names[4], "Kill (destroy)");
}

/* #28: "Pin to" pins the item; then the menu offers "Unpin from" */
static void item_menu_pin_and_unpin(void)
{
	give_mage_kit();
	chosen_item = 2;	/* Potion */
	menu_choose = '+';
	pad_item_menu();
	CHECK_INT(pad_hot[3].npins, 1);
	CHECK_STR(pad_hot[3].pin[0].name, "Potion of Cure Light Wounds");
	CHECK_INT(ran.calls, 0);	/* Nothing quaffed */

	menu_choose = 0;
	pad_item_menu();
	CHECK_STR(menu_names[1], "Unpin from Potions list (D<)");

	menu_choose = '+';
	pad_item_menu();
	CHECK_INT(pad_hot[3].npins, 0);
}

/* #28: "Pin spells" opens that list's spell browser with this book */
/* Mule commands as the server names them, for the tests below */
static int add_mule_commands(void)
{
	int first = custom_commands;
	add_cmd('O', 0, COMMAND_NEED_ITEM | COMMAND_ITEM_INVEN | COMMAND_ITEM_AMMOUNT, "Give to mule: sell");
	add_cmd(KTRL('L'), 0, COMMAND_NEED_VALUE, "Mule: buy or trade up");
	add_cmd(KTRL('T'), 0, 0, "Mule: send to town");
	add_cmd('W', 0, 0, "Mule: status");
	add_cmd('x', 0, COMMAND_NEED_VALUE | COMMAND_NEED_STRING, "Mule: add to shopping list");
	return first;
}

/* #36, #40: after the items, the inventory list has one more row,
 * "Mule...", which opens the mule's menu */
static void item_list_offers_mule_row(void)
{
	give_mage_kit();
	add_mule_commands();
	chosen_item = -1;
	pad_item_menu();
	CHECK_INT(offered_extra_n, 1);
	CHECK_STR(offered_extra[0], "Mule...");
	CHECK_INT(pad_item_extra_n, 0);	/* Only while the list is up */
}

/* #40: the mule menu lists all its commands (giving items too), named
 * without "Mule: " and capitalised; picking one runs it */
static void mule_menu_lists_and_runs_commands(void)
{
	int first;
	give_mage_kit();
	first = add_mule_commands();

	chosen_extra = 0;	/* "Mule..." */
	pad_item_menu();
	CHECK_INT(menu_count, 5);
	CHECK_STR(menu_names[0], "Give to mule: sell");
	CHECK_STR(menu_names[1], "Buy or trade up");
	CHECK_STR(menu_names[2], "Send to town");
	CHECK_STR(menu_names[3], "Status");
	CHECK_STR(menu_names[4], "Add to shopping list");
	CHECK_INT(menu_keys[0], 'O');	/* Its own key where it can */
	CHECK_INT(menu_keys[3], 'W');
	CHECK_INT(ran.calls, 0);	/* Cancelled */

	/* Pick "Send to town" by its key */
	menu_choose = menu_keys[2];
	pad_item_menu();
	CHECK_INT(ran.calls, 1);
	CHECK_INT(ran.cmd, first + 2);
	CHECK_INT(command_cmd, KTRL('T'));
}

/* #40: a menu prompt ("Title|Option|...") is shown as a menu; the value is
 * the option's number (how "Buy or trade up" offers the four mules) */
static void option_prompts_are_menus(void)
{
	menu_choose = 'b';
	CHECK_INT(pad_choose_option("Buy which mule?|Basic mule: sells (100 gold)|Smart mule: also identifies (500 gold)|Fast mule (1000 gold)|Assistant (2000 gold)"), 2);
	CHECK_INT(menu_count, 4);
	CHECK_STR(menu_names[0], "Basic mule: sells (100 gold)");
	CHECK_STR(menu_names[3], "Assistant (2000 gold)");
	menu_choose = 0;
	CHECK_INT(pad_choose_option("Buy which mule?|A|B"), 0);	/* Cancelled */
	CHECK_INT(pad_choose_option("How many? "), 0);	/* Not a menu */
}

/* #39: long book names were cut to 39 letters when saved, so pins never
 * found their book ("no book"); a cut-off name now matches its book */
static void cut_off_book_names_still_match(void)
{
	pad_hot_entry e;

	give(0, TV_MAGIC_BOOK, 12, 1, "a Book of Magic Spells [Magic for Beginners]");
	give_spell(0, 0, "Magic Missile", 1, TRUE);
	give(1, TV_MAGIC_BOOK, 12, 1, "a Book of Magic Spells [Conjurings and Tricks]");
	give_spell(1, 0, "Phase Door", 2, TRUE);

	/* As saved by 2.1.5 (cut off, with a stray space) */
	pad_hot_entry_parse("S 90 12 0 109 Phase Door|Book of Magic Spells [Conjurings and Tr ", &e);
	CHECK_STR(e.book, "Book of Magic Spells [Conjurings and Tr");
	CHECK_INT(pad_hot_find_book(&e), 1);

	/* New pins keep the whole name */
	CHECK(pad_hot_make_spell(&e, 0, 0));
	CHECK_STR(e.book, "Book of Magic Spells [Magic for Beginners]");
	CHECK_INT(pad_hot_find_book(&e), 0);

	CHECK(pad_hot_names_match("Book of Magic Spells [Magic for Beginne", "Book of Magic Spells [Magic for Beginners]"));
	CHECK(!pad_hot_names_match("Book of Magic Spells [Magic for Beginne", "Book of Magic Spells [Conjurings and Tricks]"));
	CHECK(!pad_hot_names_match("Potion of Cure", "Potion of Cure Light Wounds"));	/* Too short to be cut off */
}

/* #36: a server without mule commands: no extra rows */
static void item_list_without_mule_commands(void)
{
	give_mage_kit();
	pad_item_menu();
	CHECK_INT(offered_extra_n, 0);
}

static void item_menu_pin_spells_opens_browser(void)
{
	give_mage_kit();
	chosen_item = 0;
	menu_choose = '=';	/* The first "Pin spells" (Attack) */
	pad_item_menu();
	CHECK_INT(ran.calls, 1);
	CHECK_INT(ran.cmd, CMD_CAST);
	CHECK_INT(ran.item, 0);	/* The book, already chosen */
	CHECK_INT(ran.pin_list, HOT_RT);
	CHECK_INT(pad_preselect_item, PAD_NO_ITEM);
}

/* #5: Identify uses a learned spell first, then scrolls; unlearned spells
 * don't count */
static void identify_sources_spells_first(void)
{
	pad_ident_src src[8];
	int n;

	give(0, TV_MAGIC_BOOK, 1, 1, "a Conjurings and Tricks");
	give_spell(0, 0, "Identify", 5, TRUE);
	spell_flag[0] |= PY_SPELL_ITEM;
	give_spell(0, 1, "*Identify*", 20, FALSE);
	spell_flag[1] |= PY_SPELL_ITEM;
	give(3, TV_SCROLL, 9, 2, "a Scroll of Identify");

	n = pad_ident_sources(src, 8);
	CHECK_INT(n, 2);
	CHECK_INT(src[0].spell, 0);
	CHECK_STR(src[0].name, "Spell: Identify");
	CHECK_INT(src[1].spell, -1);
	CHECK_INT(src[1].book, 3);
}

/* #5: with one way to identify, it's used straight away on the item */
static void identify_with_one_source_needs_no_menu(void)
{
	give(3, TV_SCROLL, 9, 2, "a Scroll of Identify");
	give(4, TV_SWORD, 1, 1, "a Dagger");
	pad_identify(4);
	CHECK_INT(menu_count, 0);
	CHECK_INT(sent.calls, 1);
	CHECK_INT(sent.cmd, CMD_READ);
	CHECK_INT(sent.item, 3);
	CHECK_INT(sent.dir, 4);	/* The item to identify */
}


int main(void)
{
	/* Tap and hold */
	RUN(tap_rt_uses_most_recent_attack_spell);
	RUN(each_button_has_its_own_list);
	RUN(hold_shows_list_and_release_uses_it);
	RUN(hold_time_is_configurable);
	RUN(hold_and_x_opens_browser);
	RUN(nothing_else_happens_while_deciding);
	RUN(held_dpad_does_not_steer_browser);
	RUN(lists_start_only_in_play);
	RUN(lb_dpad_lists);
	RUN(scrolls_list_can_be_turned_off);
	RUN(escapes_tap_reads_phase_door);
	RUN(taps_fall_back_to_old_buttons);
	RUN(escapes_list_takes_only_escapes);
	RUN(hot_lists_can_be_turned_off);
	RUN(one_list_can_be_turned_off);
	RUN(release_after_list_closed_does_nothing);
	RUN(list_buttons);
	RUN(y_pins_in_spell_list);

	/* What goes in the lists */
	RUN(cast_spells_sorted_into_attack_and_utility);
	RUN(cast_from_a_list_goes_to_that_list);
	RUN(studying_is_not_recorded);
	RUN(items_go_to_the_list_for_their_command);
	RUN(list_is_recent_then_pins_then_browse);
	RUN(empty_list_offers_browser);
	RUN(pin_toggles_and_keeps_order);
	RUN(list_holds_six_pins);
	RUN(pins_need_a_browser);
	RUN(pins_are_saved_per_character);
	RUN(saved_entries_read_back);
	RUN(spells_follow_their_book);
	RUN(pins_tell_same_coloured_books_apart);
	RUN(items_tell_same_coloured_kinds_apart);
	RUN(old_saved_pins_still_match);
	RUN(items_are_found_by_kind);
	RUN(unusable_entries_are_marked);

	/* Using entries */
	RUN(using_a_spell_casts_it_with_auto_aim);
	RUN(utility_spells_ask_for_a_direction);
	RUN(utility_spells_are_not_attacks);
	RUN(spell_on_ally_still_asks);
	RUN(unusable_spell_says_why);
	RUN(using_an_item_finds_it);
	RUN(tap_uses_recent);
	RUN(tap_with_nothing_recent_opens_browser);
	RUN(held_list_choose_and_use);
	RUN(held_list_right_stick_points);
	RUN(held_list_cancel);
	RUN(held_list_y_pins_and_unpins);
	RUN(held_list_x_or_last_row_browses);
	RUN(hot_list_keys_match_labels);
	RUN(browser_rows_have_letters);
	RUN(browser_letters_skip_x_and_y);
	RUN(rumble_on_pin_and_refusal);
	RUN(sidebar_shows_what_taps_use);
	RUN(sidebar_redraws_only_when_needed);
	RUN(food_browser_lists_food_then_spells);
	RUN(potion_browser_lists_potions);
	RUN(no_books_no_spell_row);
	RUN(food_browser_pin_and_use);
	RUN(item_list_commands_are_configurable);

	/* Earlier fixes */
	RUN(quantity_y_enters_maximum);
	RUN(right_stick_points_by_angle);
	RUN(right_stick_first_push_jumps);
	RUN(item_actions_sorted_by_use);
	RUN(item_menu_offers_what_applies);
	RUN(item_menu_actions_have_command_keys);
	RUN(menu_keys_prefer_command_keys);
	RUN(identify_picker_has_keys);
	RUN(item_menu_offers_pinning);
	RUN(item_menu_pin_and_unpin);
	RUN(item_menu_pin_spells_opens_browser);
	RUN(item_list_offers_mule_row);
	RUN(mule_menu_lists_and_runs_commands);
	RUN(option_prompts_are_menus);
	RUN(cut_off_book_names_still_match);
	RUN(item_list_without_mule_commands);
	RUN(identify_sources_spells_first);
	RUN(identify_with_one_source_needs_no_menu);

	return test_report("controller");
}
