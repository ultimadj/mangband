/* File: c-pad.c */
/* Purpose: Game controller (gamepad) support, platform independent part.
 *
 * The platform layer (main-win.c) polls the controller and calls
 * pad_update() with the button and stick state. Here that state is turned
 * into keypresses, depending on what kind of prompt is waiting for input
 * (see the PAD_CTX_* contexts, which each prompt sets).
 */

#include "c-angband.h"

int pad_ctx = PAD_CTX_NONE;
int pad_preselect_item = PAD_NO_ITEM;
bool pad_used = FALSE;

void (*pad_rumble_hook)(int strength, int ms) = NULL;
bool (*pad_voice_listen_hook)(const char **phrases, int num) = NULL;
void (*pad_voice_stop_hook)(void) = NULL;

/*
 * Play-mode bindings. Each can be changed in the [Controller] section of
 * the config file. Escapes: \e = Escape, \r = Enter, ^X = Ctrl-X,
 * {items} = item action menu, {commands} = command menu,
 * {recast} = cast the last spell again (or choose one),
 * {cast} = cast a spell or pray, whichever the class uses.
 */
typedef struct pad_binding pad_binding;
struct pad_binding
{
	cptr name;    	/* Config file key */
	u32b button;  	/* Button */
	bool mod;     	/* Only while the modifier (LB) is held */
	cptr def;     	/* Default keys */
	char keys[40];	/* Actual keys */
};

static pad_binding pad_bind[] =
{
	{ "a",        PAD_A,      FALSE, ",",          "" },
	{ "b",        PAD_B,      FALSE, "\\e",        "" },
	{ "x",        PAD_X,      FALSE, "f1*t",       "" },
	{ "y",        PAD_Y,      FALSE, "{items}",    "" },
	{ "lt",       PAD_LT,     FALSE, "*",          "" },
	{ "rt",       PAD_RT,     FALSE, "{recast}",   "" },
	{ "rb",       PAD_RB,     FALSE, "{cast}",     "" },
	{ "back",     PAD_BACK,   FALSE, "C",          "" },
	{ "start",    PAD_START,  FALSE, "{commands}", "" },
	{ "l3",       PAD_L3,     FALSE, "l",          "" },
	{ "r3",       PAD_R3,     FALSE, "M",          "" },
	{ "up",       PAD_DUP,    FALSE, "<",          "" },
	{ "down",     PAD_DDOWN,  FALSE, ">",          "" },
	{ "left",     PAD_DLEFT,  FALSE, "q1",         "" },
	{ "right",    PAD_DRIGHT, FALSE, "r1",         "" },
	{ "lb_up",    PAD_DUP,    TRUE,  "A9",         "" },
	{ "lb_down",  PAD_DDOWN,  TRUE,  "R",          "" },
	{ "lb_left",  PAD_DLEFT,  TRUE,  "r9",         "" },
	{ "lb_right", PAD_DRIGHT, TRUE,  "E",          "" },
};

/* Held for the second layer: LB + stick runs, LB + D-pad more quick-slots */
#define PAD_MOD PAD_LB

/* Prefixes for LB + stick (run), right stick (alter), right stick held (tunnel) */
static char pad_run_prefix[8] = ".";
static char pad_alter_prefix[8] = "+";
static char pad_tunnel_prefix[8] = "T";

/* Timing, in milliseconds */
static int pad_move_delay = 200;	/* Hold this long before walking on */
static int pad_move_repeat = 180;	/* Then one step this often */
static int pad_menu_delay = 350;
static int pad_menu_repeat = 110;
static int pad_tunnel_delay = 450;	/* Hold the right stick this long to keep digging */
static int pad_tunnel_repeat = 250;	/* Then one dig this often */

/* State */
static u32b pad_old_buttons = 0;
static int pad_held_dir = 5;
static int pad_held_rdir = 5;
static u32b pad_rdir_next = 0;
static u32b pad_dir_next = 0;
static s16b pad_last_hp = -1;

static char pad_voice_buf[80];
static bool pad_voice_ready = FALSE;


/*
 * Translate a binding from the config file into keys
 */
static void pad_unescape(char *dst, size_t len, cptr src)
{
	size_t n = 0;

	while (*src && n + 1 < len)
	{
		if (src[0] == '\\' && src[1] == 'e') { dst[n++] = ESCAPE; src += 2; }
		else if (src[0] == '\\' && src[1] == 'r') { dst[n++] = '\r'; src += 2; }
		else if (src[0] == '\\' && src[1] == '\\') { dst[n++] = '\\'; src += 2; }
		else if (src[0] == '^' && src[1]) { dst[n++] = KTRL(src[1]); src += 2; }
		else if (!strncmp(src, "{items}", 7)) { dst[n++] = PAD_KEY_ITEMS; src += 7; }
		else if (!strncmp(src, "{commands}", 10)) { dst[n++] = PAD_KEY_CMDS; src += 10; }
		else if (!strncmp(src, "{recast}", 8)) { dst[n++] = PAD_KEY_RECAST; src += 8; }
		else if (!strncmp(src, "{cast}", 6)) { dst[n++] = PAD_KEY_CAST; src += 6; }
		else dst[n++] = *src++;
	}
	dst[n] = '\0';
}

void pad_init(void)
{
	size_t i;

	for (i = 0; i < N_ELEMENTS(pad_bind); i++)
	{
		pad_unescape(pad_bind[i].keys, sizeof(pad_bind[i].keys),
			conf_get_string("Controller", pad_bind[i].name, pad_bind[i].def));
	}
	pad_unescape(pad_run_prefix, sizeof(pad_run_prefix),
		conf_get_string("Controller", "run", "."));
	pad_unescape(pad_alter_prefix, sizeof(pad_alter_prefix),
		conf_get_string("Controller", "alter", "+"));

	pad_unescape(pad_tunnel_prefix, sizeof(pad_tunnel_prefix),
		conf_get_string("Controller", "tunnel", "T"));

	pad_move_delay = conf_get_int("Controller", "move_delay", pad_move_delay);
	pad_move_repeat = conf_get_int("Controller", "move_repeat", pad_move_repeat);
	pad_tunnel_repeat = conf_get_int("Controller", "tunnel_repeat", pad_tunnel_repeat);
}

int pad_set_ctx(int ctx)
{
	int old = pad_ctx;
	pad_ctx = ctx;
	return old;
}


static void pad_keys(cptr keys)
{
	while (*keys) Term_keypress(*keys++);
}

static void pad_key(char key)
{
	Term_keypress(key);
}

/* Is the key queue empty? */
static bool pad_queue_empty(void)
{
	return (Term->key_head == Term->key_tail);
}

/* Keypad direction (1-9) of the D-pad */
static int pad_dpad_dir(u32b buttons)
{
	int dx = ((buttons & PAD_DRIGHT) ? 1 : 0) - ((buttons & PAD_DLEFT) ? 1 : 0);
	int dy = ((buttons & PAD_DDOWN) ? 1 : 0) - ((buttons & PAD_DUP) ? 1 : 0);
	return 5 + dx - 3 * dy;
}


/*
 * Send the keys for a stick/D-pad direction in the current context
 */
static void pad_dir_key(int dir, u32b buttons, bool first)
{
	char d = I2D(dir);

	switch (pad_ctx)
	{
		case PAD_CTX_PLAY:
			if (buttons & PAD_MOD) pad_keys(pad_run_prefix);
			pad_key(d);
			break;

		case PAD_CTX_ITEM:
		case PAD_CTX_STOCK:
		case PAD_CTX_SPELL:
			if (dir == 8) pad_key(PAD_KEY_UP);
			else if (dir == 2) pad_key(PAD_KEY_DOWN);
			/* Switch pack/equipment, or spellbook */
			else if ((dir == 4 || dir == 6) && first && pad_ctx != PAD_CTX_STOCK)
				pad_key('/');
			break;

		case PAD_CTX_QTY:
			if (dir == 8) pad_key(PAD_KEY_UP);
			else if (dir == 2) pad_key(PAD_KEY_DOWN);
			else if (dir == 4) pad_key(PAD_KEY_LEFT);
			else if (dir == 6) pad_key(PAD_KEY_RIGHT);
			break;

		case PAD_CTX_STORE:
			/* Next page of the shop's stock */
			if ((dir == 4 || dir == 6) && first) pad_key(' ');
			break;

		case PAD_CTX_YESNO:
		case PAD_CTX_TEXT:
			break;

		/* Menus, directions, targeting and server screens use digits */
		default:
			pad_key(d);
			break;
	}
}

/*
 * Handle a held stick/D-pad direction, with key repeat
 */
static void pad_direction(int dir, u32b buttons, u32b now)
{
	bool play = (pad_ctx == PAD_CTX_PLAY);

	if (dir == 5)
	{
		pad_held_dir = 5;
		return;
	}

	/* New direction: act at once */
	if (dir != pad_held_dir)
	{
		pad_held_dir = dir;
		pad_dir_key(dir, buttons, TRUE);
		pad_dir_next = now + (play ? pad_move_delay : pad_menu_delay);
		return;
	}

	/* Held: repeat */
	if ((s32b)(now - pad_dir_next) < 0) return;

	if (play)
	{
		/* Running happens once per push */
		if (buttons & PAD_MOD) return;

		/* Never queue up moves */
		if (!pad_queue_empty()) return;

		pad_dir_key(dir, buttons, FALSE);
		pad_dir_next = now + pad_move_repeat;
	}
	else
	{
		pad_dir_key(dir, buttons, FALSE);
		pad_dir_next = now + pad_menu_repeat;
	}
}


/*
 * Send the keys for a button press in the current context
 */
static void pad_button(u32b b, u32b held)
{
	size_t i;

	switch (pad_ctx)
	{
		case PAD_CTX_PLAY:
		{
			/* Modifier layer first, then the normal binding */
			if (held & PAD_MOD)
			{
				for (i = 0; i < N_ELEMENTS(pad_bind); i++)
				{
					if (pad_bind[i].mod && pad_bind[i].button == b)
					{
						pad_keys(pad_bind[i].keys);
						return;
					}
				}
			}
			for (i = 0; i < N_ELEMENTS(pad_bind); i++)
			{
				if (!pad_bind[i].mod && pad_bind[i].button == b)
				{
					pad_keys(pad_bind[i].keys);
					return;
				}
			}
			break;
		}

		case PAD_CTX_STORE:
			if (b == PAD_A) pad_key('p');
			else if (b == PAD_X) pad_key('s');
			else if (b == PAD_Y) pad_key('l');
			else if (b == PAD_B) pad_key(ESCAPE);
			else if (b == PAD_LB || b == PAD_RB) pad_key(' ');
			break;

		case PAD_CTX_ITEM:
			if (b == PAD_A || b == PAD_START) pad_key(PAD_KEY_SELECT);
			else if (b == PAD_B) pad_key(ESCAPE);
			else if (b == PAD_X) pad_key('/');
			else if (b == PAD_Y) pad_key('-');
			break;

		case PAD_CTX_STOCK:
			if (b == PAD_A || b == PAD_START) pad_key(PAD_KEY_SELECT);
			else if (b == PAD_B) pad_key(ESCAPE);
			break;

		case PAD_CTX_SPELL:
			if (b == PAD_A || b == PAD_START) pad_key(PAD_KEY_SELECT);
			else if (b == PAD_B) pad_key(ESCAPE);
			else if (b == PAD_LB || b == PAD_RB) pad_key('/');
			break;

		case PAD_CTX_DIR:
			if (b == PAD_A) pad_key('t');
			else if (b == PAD_LT) pad_key('*');
			else if (b == PAD_B) pad_key(ESCAPE);
			break;

		case PAD_CTX_TARGET:
			if (b == PAD_A) pad_key('t');
			else if (b == PAD_B) pad_key(ESCAPE);
			else if (b == PAD_LB) pad_key('-');
			else if (b == PAD_RB) pad_key(' ');
			break;

		case PAD_CTX_YESNO:
			if (b == PAD_A) pad_key('y');
			else if (b == PAD_B) pad_key('n');
			break;

		case PAD_CTX_MENU:
			if (b == PAD_A) pad_key('\r');
			else if (b == PAD_B) pad_key(ESCAPE);
			else if (b == PAD_START) pad_key(PAD_KEY_CMDS);
			else if (b == PAD_LB) pad_keys("88888888");
			else if (b == PAD_RB) pad_keys("22222222");
			break;

		case PAD_CTX_INTERACT:
			if (b == PAD_A) pad_key('\r');
			else if (b == PAD_B) pad_key(ESCAPE);
			else if (b == PAD_LB) pad_key('9');
			else if (b == PAD_RB) pad_key('3');
			else if (b == PAD_X) pad_key(' ');
			break;

		case PAD_CTX_QTY:
			/* Y: the maximum. Clear the entry, then a letter means "all" */
			if (b == PAD_Y) pad_keys("\010\010\010\010\010\010\010\010a\r");
			else if (b == PAD_A || b == PAD_START) pad_key('\r');
			else if (b == PAD_B) pad_key(ESCAPE);
			break;

		/* Text, "-more-" and anything else */
		default:
			if (b == PAD_A || b == PAD_START) pad_key('\r');
			else if (b == PAD_B) pad_key(ESCAPE);
			break;
	}
}


/*
 * Rumble once when health drops below the hitpoint warning level
 */
static void pad_check_rumble(void)
{
	int warn;

	if (!pad_rumble_hook || !p_ptr->mhp || !p_ptr->hitpoint_warn) return;

	warn = (p_ptr->mhp * p_ptr->hitpoint_warn) / 10;
	if ((pad_last_hp > warn) && (p_ptr->chp <= warn))
		pad_rumble_hook(40000, 400);

	pad_last_hp = p_ptr->chp;
}


/* Right stick in lists: its angle (0..999, clockwise from up) picks a row */
static int pad_jump_frac = 0;
static int pad_jump_sent = -1;

int pad_jump_index(int count)
{
	int idx;
	if (count <= 0) return 0;
	idx = (pad_jump_frac * count) / 1000;
	return (idx >= count) ? count - 1 : idx;
}

static bool pad_list_ctx(void)
{
	return (pad_ctx == PAD_CTX_ITEM || pad_ctx == PAD_CTX_SPELL ||
	        pad_ctx == PAD_CTX_STOCK || pad_ctx == PAD_CTX_MENU);
}

static void pad_list_jump(int rfrac)
{
	int diff;

	if (rfrac < 0 || !pad_list_ctx())
	{
		pad_jump_sent = -1;
		return;
	}

	/* Follow the stick as it rolls; ignore tiny wobbles */
	if (!pad_queue_empty()) return;
	if (pad_jump_sent >= 0)
	{
		diff = rfrac - pad_jump_sent;
		if (diff < 0) diff = -diff;
		if (diff > 500) diff = 1000 - diff;	/* Shorter way round the dial */
		if (diff < 10) return;
	}

	pad_jump_frac = rfrac;
	pad_jump_sent = rfrac;
	pad_key(PAD_KEY_JUMP);
}

void pad_update(u32b buttons, int ldir, int rdir, int rfrac, u32b now_ms)
{
	u32b pressed = buttons & ~pad_old_buttons;
	int dir = ldir;
	u32b b;

	pad_old_buttons = buttons;

	if (pressed || ldir != 5 || rdir != 5) pad_used = TRUE;

	pad_check_rumble();

	/* Buttons, in a fixed order */
	for (b = 1; b <= PAD_RT; b <<= 1)
	{
		if (!(pressed & b)) continue;

		/* Outside of play the D-pad is a direction, not a button */
		if ((b & (PAD_DUP | PAD_DDOWN | PAD_DLEFT | PAD_DRIGHT)) &&
		    (pad_ctx != PAD_CTX_PLAY)) continue;

		pad_button(b, buttons);
	}

	/* Right stick: open/tunnel/disarm in that direction, without moving.
	 * Once per push out of the center; held, it keeps tunnelling (a
	 * repeated "alter" would open and close a door again). */
	if (pad_ctx == PAD_CTX_PLAY && rdir != 5)
	{
		if (pad_held_rdir == 5)
		{
			pad_keys(pad_alter_prefix);
			pad_key(I2D(rdir));
			pad_rdir_next = now_ms + pad_tunnel_delay;
		}
		else if ((s32b)(now_ms - pad_rdir_next) >= 0 && pad_queue_empty())
		{
			pad_keys(pad_tunnel_prefix);
			pad_key(I2D(rdir));
			pad_rdir_next = now_ms + pad_tunnel_repeat;
		}
	}
	pad_held_rdir = rdir;

	/* Right stick in a list: point at a spot in it */
	pad_list_jump(rfrac);

	/* Directions: the D-pad steers prompts too */
	if (pad_ctx != PAD_CTX_PLAY)
	{
		int d = pad_dpad_dir(buttons);
		if (d != 5) dir = d;
		else if (pad_ctx == PAD_CTX_TARGET) dir = rdir;
	}

	pad_direction(dir, buttons, now_ms);
}

void pad_release(void)
{
	pad_old_buttons = 0;
	pad_held_dir = 5;
	pad_held_rdir = 5;
	pad_jump_sent = -1;
}


/*** Voice ***/

void pad_voice_heard(const char *phrase)
{
	my_strcpy(pad_voice_buf, phrase, sizeof(pad_voice_buf));
	pad_voice_ready = TRUE;
	Term_keypress(PAD_KEY_VOICE);
}

bool pad_voice_take(char *buf, int len)
{
	if (!pad_voice_ready) return FALSE;
	my_strcpy(buf, pad_voice_buf, len);
	pad_voice_ready = FALSE;
	return TRUE;
}


/*** Item action menu ***/

#define PAD_MENU_MAX	64
#define PAD_ACT_IDENTIFY	1000	/* Not a server command: see pad_identify() */

static cptr *pad_pick_names;

static void pad_pick_entry(menu_type *menu, int oid, bool cursor, int row, int col, int width)
{
	byte attr = (cursor ? TERM_L_BLUE : TERM_WHITE);
	Term_putstr(col, row, width, attr, pad_pick_names[oid]);
}

/*
 * Small pop-up list under a yellow title. Returns the chosen index, or -1.
 */
static int pad_pick(cptr title, cptr *names, int n)
{
	int old_ctx, cursor = 0;
	menu_type menu;
	menu_iter iter = { 0, 0, 0, pad_pick_entry, NULL };
	region area;
	event_type evt;
	char buf[80];
	int x, y = 1, w = 40, h = n + 2;

	x = Term->wid - w - 1;
	area.col = x + 2;
	area.row = y + 2;
	area.width = w - 3;
	area.page_rows = n;

	pad_pick_names = names;
	WIPE(&menu, menu);
	menu.cmd_keys = "\n\r";
	menu.count = n;
	menu_init2(&menu, find_menu_skin(MN_SCROLL), &iter, &area);

	Term_save();
	window_make(x, y, x + w, y + h + 1);
	my_strcpy(buf, title, sizeof(buf));
	buf[w - 3] = '\0';
	Term_putstr(x + 2, y + 1, -1, TERM_YELLOW, buf);
	if (!screen_icky)
	{
		section_icky_row = y + h + 3;
		section_icky_col = -w - 2;
	}

	old_ctx = pad_set_ctx(PAD_CTX_MENU);
	evt = menu_select(&menu, &cursor, 0);
	pad_set_ctx(old_ctx);

	Term_load();
	section_icky_row = section_icky_col = 0;

	return (evt.type == EVT_SELECT) ? evt.index : -1;
}

/* Id of the (non-store) command bound to key 'c', or -1 */
static int pad_find_cmd(char c)
{
	int i;
	for (i = 0; i < custom_commands; i++)
	{
		if (custom_command[i].flag & COMMAND_STORE) continue;
		if (custom_command[i].m_catch == c) return i;
	}
	return -1;
}

/* Ways to identify: learned spells first, then scrolls */
typedef struct
{
	int book;	/* Inventory slot of the book or scroll */
	int spell;	/* Spell in the book, or -1 for a scroll */
	char name[80];
} pad_ident_src;

static int pad_ident_sources(pad_ident_src *src, int max)
{
	int i, s, n = 0;

	/* Spells (plain Identify first, then *Identify*) */
	for (i = 0; i < INVEN_WIELD && i < 26; i++)
	{
		if (inventory[i].tval != c_info[pclass].spell_book) continue;
		for (s = 0; s < SPELLS_PER_BOOK && n < max; s++)
		{
			byte f = spell_flag[i * SPELLS_PER_BOOK + s];
			if (spell_info[i][s][0] == '\0') break;
			if (!my_stristr(spell_info[i][s], "Identify")) continue;
			if (!(f & PY_SPELL_LEARNED) || (f & PY_SPELL_FORGOTTEN)) continue;
			if (!(f & PY_SPELL_ITEM)) continue;
			src[n].book = i;
			src[n].spell = s;
			{
				/* Lines look like "  a) Identify<padding>Lv Mana Fail" */
				char nm[32];
				int len;
				my_strcpy(nm, spell_info[i][s] + 5, 31);
				for (len = strlen(nm); len > 0 && nm[len - 1] == ' '; len--) nm[len - 1] = '\0';
				strnfmt(src[n].name, sizeof(src[n].name), "Spell: %s", nm);
			}
			n++;
		}
	}

	/* Scrolls (whatever "read" accepts) */
	s = pad_find_cmd('r');
	for (i = 0; s >= 0 && i < INVEN_WIELD && n < max; i++)
	{
		if (!inventory[i].tval || !command_tester_okay(s, i)) continue;
		if (!my_stristr(inventory_name[i], "Identify")) continue;
		src[n].book = i;
		src[n].spell = -1;
		strnfmt(src[n].name, sizeof(src[n].name), "Scroll: %s", inventory_name[i]);
		n++;
	}

	return n;
}

/*
 * Identify 'item' with a spell or scroll, asking which if there's a choice.
 * The target goes in the "direction" slot, which the server reads as the
 * item to identify for both reading and casting.
 */
static void pad_identify(int item)
{
	pad_ident_src src[16];
	cptr names[16];
	int i, n, pick = 0, cmd;

	n = pad_ident_sources(src, 16);
	if (!n)
	{
		c_msg_print("You have no Identify spell or scroll.");
		return;
	}
	if (n > 1)
	{
		for (i = 0; i < n; i++) names[i] = src[i].name;
		pick = pad_pick("Identify with:", names, n);
		if (pick < 0) return;
	}

	if (src[pick].spell >= 0)
	{
		cmd = pad_find_cmd(cmd_cast_key());
		if (cmd < 0) return;
		send_custom_command((byte)cmd, (char)src[pick].book, (char)item,
			src[pick].spell, "");
	}
	else
	{
		cmd = pad_find_cmd('r');
		if (cmd < 0) return;
		send_custom_command((byte)cmd, (char)src[pick].book, (char)item, 0, "");
	}
}

/*
 * Sort rank of an item action: the item's main use first, then study,
 * then everything else, with item housekeeping (inspect, inscribe, drop,
 * destroy) last.
 */
static int pad_action_rank(char key)
{
	static const char order[] = "mpqrEazuAfwtGv";
	static const char last[] = "I{}dk";
	const char *p;

	if (key && (p = strchr(order, key))) return (int)(p - order);
	if (key && (p = strchr(last, key))) return 100 + (int)(p - last);
	return 50;
}

/*
 * Choose an item, then one of the commands that can be used on it
 */
void pad_item_menu(void)
{
	int item, i, n = 0, choice;
	int cmds[PAD_MENU_MAX];
	cptr names[PAD_MENU_MAX];
	object_type *o_ptr;

	/* Choose the item */
	item_tester_tval = 0;
	if (!c_get_item(&item, "Use which item? ", TRUE, TRUE, FALSE)) return;
	if (item < 0) return;
	o_ptr = &inventory[item];

	/* Find the commands that accept it */
	for (i = 0; i < custom_commands && n < PAD_MENU_MAX - 1; i++)
	{
		custom_command_type *cc_ptr = &custom_command[i];

		if (cc_ptr->flag & (COMMAND_STORE | COMMAND_ITEM_QUICK | COMMAND_ITEM_STORE)) continue;
		if (item < INVEN_WIELD && !(cc_ptr->flag & COMMAND_ITEM_INVEN)) continue;
		if (item >= INVEN_WIELD && !(cc_ptr->flag & COMMAND_ITEM_EQUIP)) continue;
		if (!command_tester_okay(i, item)) continue;

		/* Spell commands only for this class's books (study, cast/pray) */
		if ((cc_ptr->flag & COMMAND_TEST_SPELL) &&
		    (c_info[pclass].spell_book != cc_ptr->tval)) continue;

		cmds[n] = i;
		names[n] = STRZERO(cc_ptr->display) ? cc_ptr->prompt : cc_ptr->display;
		if (cc_ptr->m_catch == 'k') names[n] = "Kill (destroy)";
		n++;
	}

	/* Identify, with a spell or a scroll */
	{
		pad_ident_src src[1];
		if (pad_ident_sources(src, 1))
		{
			cmds[n] = PAD_ACT_IDENTIFY;
			names[n++] = "Identify";
		}
	}

	/* Most common uses first (stable insertion sort; Identify before housekeeping) */
	for (i = 1; i < n; i++)
	{
		int c = cmds[i], j = i;
		cptr nm = names[i];
		int r = (c == PAD_ACT_IDENTIFY) ? 60 : pad_action_rank(custom_command[c].m_catch);

		while (j > 0)
		{
			int pc = cmds[j - 1];
			int pr = (pc == PAD_ACT_IDENTIFY) ? 60 : pad_action_rank(custom_command[pc].m_catch);
			if (pr <= r) break;
			cmds[j] = cmds[j - 1];
			names[j] = names[j - 1];
			j--;
		}
		cmds[j] = c;
		names[j] = nm;
	}

	(void)o_ptr;
	if (!n)
	{
		c_msg_print("You can't do anything with that.");
		return;
	}

	choice = pad_pick(inventory_name[item], names, n);
	if (choice < 0) return;

	if (cmds[choice] == PAD_ACT_IDENTIFY)
	{
		pad_identify(item);
		return;
	}

	/* Run the command with the item already chosen */
	pad_preselect_item = item;
	command_cmd = custom_command[cmds[choice]].m_catch;
	cmd_custom((byte)cmds[choice]);
	pad_preselect_item = PAD_NO_ITEM;
}
