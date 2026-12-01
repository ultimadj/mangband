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
cptr pad_item_extra[PAD_ITEM_EXTRA_MAX];
int pad_item_extra_n = 0;
int pad_item_extra_chosen = -1;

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
 * Hot lists. A hot-list button is "pending" from the press until it is
 * released (a tap: use the most recent entry), X is pressed (open the
 * browser) or it has been held for pad_hot_hold ms (show the list, which
 * is "open" until the button is released). "Done" means the press has been
 * used up; the button is ignored until it is released.
 */
enum { HOT_IDLE, HOT_PENDING, HOT_OPEN, HOT_DONE };
static int pad_hot_state = HOT_IDLE;
static int pad_hot_cur = -1;     	/* List whose button is down */
static u32b pad_hot_btn = 0;    	/* That button */
static u32b pad_hot_t0 = 0;     	/* When it was pressed */
static int pad_hot_hold = 220;  	/* Hold this long to show the list */
static int pad_hot_key_list = -1;	/* List for the PAD_KEY_HOT* key sent */
static bool pad_hot_enabled = TRUE;
static int pad_hot_for_button(u32b b, bool mod);
static void pad_hot_init(void);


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

	pad_hot_init();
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

		case PAD_CTX_HOT:
			if (dir == 8) pad_key(PAD_KEY_UP);
			else if (dir == 2) pad_key(PAD_KEY_DOWN);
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
			else if (b == PAD_Y) pad_key(PAD_KEY_PIN);
			break;

		case PAD_CTX_HOT:
			if (b == PAD_A || b == PAD_START) pad_key(PAD_KEY_SELECT);
			else if (b == PAD_B) pad_key(ESCAPE);
			else if (b == PAD_Y) pad_key(PAD_KEY_PIN);
			else if (b == PAD_X) pad_key(PAD_KEY_HOTBROWSE);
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
	        pad_ctx == PAD_CTX_STOCK || pad_ctx == PAD_CTX_MENU ||
	        pad_ctx == PAD_CTX_HOT);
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
	u32b released = pad_old_buttons & ~buttons;
	int dir = ldir;
	u32b b;
	bool busy;

	pad_old_buttons = buttons;

	if (pressed || ldir != 5 || rdir != 5) pad_used = TRUE;

	pad_check_rumble();

	/* Hot lists: tell a tap from a hold */
	if (pad_hot_state != HOT_IDLE)
	{
		if (released & pad_hot_btn)
		{
			/* Tap: the most recent entry. Release of a shown list: use the
			 * highlighted entry (also fine if the list isn't up yet). */
			if (pad_hot_state == HOT_PENDING)
			{
				pad_hot_key_list = pad_hot_cur;
				pad_key(PAD_KEY_HOTTAP);
			}
			else if (pad_hot_state == HOT_OPEN)
				pad_key(PAD_KEY_SELECT);
			pad_hot_state = HOT_IDLE;
			pad_hot_btn = 0;
		}
		else if (pad_hot_state == HOT_PENDING)
		{
			if (pressed & PAD_X)
			{
				pad_hot_key_list = pad_hot_cur;
				pad_key(PAD_KEY_HOTBROWSE);
				pad_hot_state = HOT_DONE;
				pressed &= ~PAD_X;
			}
			else if ((s32b)(now_ms - pad_hot_t0) >= pad_hot_hold)
			{
				pad_hot_key_list = pad_hot_cur;
				pad_key(PAD_KEY_HOT);
				pad_hot_state = HOT_OPEN;
			}
		}
	}
	else if (pad_ctx == PAD_CTX_PLAY && pad_hot_enabled)
	{
		for (b = 1; b <= PAD_RT; b <<= 1)
		{
			int l;
			if (!(pressed & b)) continue;
			if ((l = pad_hot_for_button(b, (buttons & PAD_MOD) ? TRUE : FALSE)) < 0) continue;
			pad_hot_state = HOT_PENDING;
			pad_hot_cur = l;
			pad_hot_btn = b;
			pad_hot_t0 = now_ms;
			break;
		}
	}

	/* The held hot-list button does nothing else (in a browser, a held
	 * D-pad direction would otherwise move the cursor) */
	if (pad_hot_state != HOT_IDLE)
	{
		buttons &= ~pad_hot_btn;
		pressed &= ~pad_hot_btn;
	}

	/* Waiting to see if it's a tap, or the list is about to come up:
	 * don't play meanwhile */
	busy = ((pad_hot_state == HOT_PENDING || pad_hot_state == HOT_OPEN) &&
	        pad_ctx == PAD_CTX_PLAY);
	if (busy)
	{
		pressed = 0;
		dir = 5;
		rdir = 5;
	}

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
	pad_hot_state = HOT_IDLE;
	pad_hot_btn = 0;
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

/* Can 'c' be a menu key? Not digits (they move the cursor), space, Enter,
 * Escape or controller keys. */
static bool pad_menu_key_ok(char c)
{
	if ((byte)c >= 0x80 || !isgraph((unsigned char)c)) return FALSE;
	if (isdigit((unsigned char)c)) return FALSE;
	return TRUE;
}

/*
 * Keys for a menu's 'n' entries, in 'out' (n + 1 chars): the preferred key
 * of each entry ('prefer', may be NULL) when it's free and allowed, else the
 * first free letter (a-z, then A-Z).
 */
static void pad_menu_keys(char *out, cptr prefer, int n)
{
	static const char spare[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
	int i;
	cptr s;

	for (i = 0; i < n; i++) out[i] = '\0';
	out[n] = '\0';

	/* Preferred keys first, so a later entry can't take an earlier one's key */
	for (i = 0; prefer && i < n; i++)
	{
		char c = prefer[i];
		if (pad_menu_key_ok(c) && !memchr(out, c, n)) out[i] = c;
	}

	/* The rest get spare letters */
	for (i = 0; i < n; i++)
	{
		if (out[i]) continue;
		for (s = spare; *s; s++) if (!memchr(out, *s, n)) break;
		out[i] = *s ? *s : '?';
	}
}

/*
 * Small pop-up list under a yellow title, each entry with a key that picks
 * it from the keyboard (see pad_menu_keys; 'prefer' may be NULL). Returns
 * the chosen index, or -1.
 */
static int pad_pick(cptr title, cptr *names, cptr prefer, int n)
{
	int old_ctx, cursor = 0;
	menu_type menu;
	menu_iter iter = { 0, 0, 0, pad_pick_entry, NULL };
	region area;
	event_type evt;
	char buf[80];
	char keys[PAD_MENU_MAX + 1];
	int x, y = 1, w = 40, h = n + 2;

	if (n > PAD_MENU_MAX) n = PAD_MENU_MAX;
	pad_menu_keys(keys, prefer, n);

	x = Term->wid - w - 1;
	area.col = x + 2;
	area.row = y + 2;
	area.width = w - 3;
	area.page_rows = n;

	pad_pick_names = names;
	WIPE(&menu, menu);
	menu.cmd_keys = "\n\r";
	menu.count = n;
	menu.selections = keys;
	menu_init2(&menu, find_menu_skin(MN_SCROLL), &iter, &area);
	menu.selections = keys;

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
		pick = pad_pick("Identify with:", names, NULL, n);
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

/* Item menu actions that aren't server commands: pinning to hot lists
 * (PAD_ACT_HOT + list: pin/unpin this item; PAD_ACT_HOT_SPELLS + list:
 * pick spells from this book to pin). See the hot list section. */
#define PAD_ACT_HOT        	2000
#define PAD_ACT_HOT_SPELLS 	2100
static int pad_hot_item_actions(int item, int *cmds, cptr *names, int n, int max);
static void pad_hot_item_action_run(int act, int item);

/* Sort rank of an item menu entry (see pad_action_rank) */
static int pad_menu_rank(int c)
{
	if (c == PAD_ACT_IDENTIFY) return 60;
	if (c >= PAD_ACT_HOT) return 70;	/* Pinning, before housekeeping */
	return pad_action_rank(custom_command[c].m_catch);
}

/*
 * The pack mule's commands, as the server names them ("Give to mule: ..."
 * and "Mule: ..."), in its order: their ids in 'ids' (up to 'max'; NULL
 * just counts). Returns how many.
 */
static int pad_mule_commands(int *ids, int max)
{
	int i, n = 0;
	for (i = 0; i < custom_commands; i++)
	{
		custom_command_type *cc_ptr = &custom_command[i];
		if (cc_ptr->flag & COMMAND_STORE) continue;
		if (strncmp(cc_ptr->display, "Mule:", 5) && strncmp(cc_ptr->display, "Give to mule:", 13)) continue;
		if (ids && n < max) ids[n] = i;
		n++;
	}
	return n;
}

/*
 * A command prompt that is a menu: "Title|Option 1|Option 2...". Shows
 * the options as a menu under the title and returns the number of the one
 * chosen (1 = the first), or 0 if cancelled or not a menu prompt.
 */
int pad_choose_option(cptr prompt)
{
	char buf[MSG_LEN], *p, *bar;
	cptr names[PAD_MENU_MAX];
	int n = 0, choice;

	if (!prompt || !strchr(prompt, '|')) return 0;
	my_strcpy(buf, prompt, sizeof(buf));
	p = strchr(buf, '|');
	*p++ = '\0';
	while (p && *p && n < PAD_MENU_MAX)
	{
		names[n++] = p;
		bar = strchr(p, '|');
		if (bar) *bar++ = '\0';
		p = bar;
	}
	if (!n) return 0;
	choice = pad_pick(buf, names, NULL, n);
	return (choice < 0) ? 0 : choice + 1;
}

/*
 * The pack mule's menu (Y, then "Mule..." after the items): every mule
 * command, named without the "Mule: " in front, with its key.
 */
void pad_mule_menu(void)
{
	static char label[PAD_MENU_MAX][MAX_CHARS];
	int ids[PAD_MENU_MAX];
	cptr names[PAD_MENU_MAX];
	char prefer[PAD_MENU_MAX + 1];
	int i, n = pad_mule_commands(ids, PAD_MENU_MAX), choice;

	if (n > PAD_MENU_MAX) n = PAD_MENU_MAX;
	if (!n) return;
	for (i = 0; i < n; i++)
	{
		cptr d = custom_command[ids[i]].display;
		my_strcpy(label[i], !strncmp(d, "Mule: ", 6) ? d + 6 : d, sizeof(label[i]));
		label[i][0] = toupper((unsigned char)label[i][0]);
		names[i] = label[i];
		prefer[i] = custom_command[ids[i]].m_catch;
	}
	prefer[n] = '\0';

	choice = pad_pick("Mule", names, prefer, n);
	if (choice < 0) return;
	command_cmd = custom_command[ids[choice]].m_catch;
	cmd_custom((byte)ids[choice]);
}

/* Preferred key of an item menu entry: the command's own key */
static char pad_menu_pref_key(int c)
{
	if (c == PAD_ACT_IDENTIFY) return 'i';
	if (c >= PAD_ACT_HOT_SPELLS) return '=';
	if (c >= PAD_ACT_HOT) return '+';
	return custom_command[c].m_catch;
}

/*
 * Choose an item, then one of the commands that can be used on it
 */
void pad_item_menu(void)
{
	int item, i, n = 0, choice;
	int cmds[PAD_MENU_MAX];
	cptr names[PAD_MENU_MAX];
	char prefer[PAD_MENU_MAX + 1];
	object_type *o_ptr;
	bool got;

	/* After the items: "Mule...", the pack mule's menu (when the server
	 * has a mule) */
	pad_item_extra_n = 0;
	pad_item_extra_chosen = -1;
	if (pad_mule_commands(NULL, 0)) pad_item_extra[pad_item_extra_n++] = "Mule...";

	/* Choose the item (or the mule) */
	item_tester_tval = 0;
	got = c_get_item(&item, "Use which item? ", TRUE, TRUE, FALSE);
	i = pad_item_extra_chosen;
	pad_item_extra_n = 0;
	pad_item_extra_chosen = -1;
	if (i >= 0)
	{
		pad_mule_menu();
		return;
	}
	if (!got) return;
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

	/* Pin it to a hot list (food, potions, scrolls; spells from a book) */
	n = pad_hot_item_actions(item, cmds, names, n, PAD_MENU_MAX);

	/* Most common uses first (stable insertion sort) */
	for (i = 1; i < n; i++)
	{
		int c = cmds[i], j = i;
		cptr nm = names[i];
		int r = pad_menu_rank(c);

		while (j > 0 && pad_menu_rank(cmds[j - 1]) > r)
		{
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

	/* Each action's key is the game's own command key where there is one,
	 * so the keyboard works too */
	for (i = 0; i < n; i++) prefer[i] = pad_menu_pref_key(cmds[i]);
	prefer[n] = '\0';

	choice = pad_pick(inventory_name[item], names, prefer, n);
	if (choice < 0) return;

	if (cmds[choice] == PAD_ACT_IDENTIFY)
	{
		pad_identify(item);
		return;
	}
	if (cmds[choice] >= PAD_ACT_HOT)
	{
		pad_hot_item_action_run(cmds[choice], item);
		return;
	}

	/* Run the command with the item already chosen */
	pad_preselect_item = item;
	command_cmd = custom_command[cmds[choice]].m_catch;
	cmd_custom((byte)cmds[choice]);
	pad_preselect_item = PAD_NO_ITEM;
}



/*** Hot lists ***/

/*
 * Each hot list belongs to a button. Its first row is the entry last used
 * from it, then come the pinned entries (which keep their places, so the
 * most recent entry can be listed twice). Entries are spells (by spellbook
 * kind and spell number, so moving the book doesn't matter) or items (by
 * kind). Pins are saved per character in the [Hotlist-<name>] section of
 * the config file.
 *
 * Config, [Controller] section:
 *   hot_lists = 0         turn hot lists off (the old bindings come back)
 *   hot_hold = 220        ms to hold a button before its list shows
 *   hot_rt = 0 (etc.)     turn off one list: rt, rb, escape, left, food, lb_right
 *   hot_food_cmd = E      item lists: the command that uses the items
 *   hot_food_spells = Hunger   item lists: spells also offered (names
 *                         containing any of these comma-separated words)
 *
 * Layout: RT attack spells, RB utility spells, D-pad right escapes (Phase
 * Door), D-pad left potions, LB + D-pad left food (over potions), LB +
 * D-pad right scrolls. Word of Recall is the Phial on LB + D-pad up.
 */

#define PAD_HOT_LISTS	6
#define PAD_HOT_PINS	6
#define PAD_HOT_ROWS	48

#define HOT_RT	0	/* Attack spells */
#define HOT_RB	1	/* Utility spells */

enum { HOT_NONE = 0, HOT_SPELL, HOT_ITEM };

typedef struct pad_hot_entry pad_hot_entry;
struct pad_hot_entry
{
	byte kind;      	/* HOT_NONE, HOT_SPELL or HOT_ITEM */
	byte tval, sval;	/* The spellbook, or the item */
	s16b spell;     	/* Spell in the book (+SPELL_PROJECTED: on an ally) */
	char cmd;       	/* Command key that uses it */
	char name[MAX_CHARS];  	/* Name, for when it isn't in the pack (items: also
	                 	 * what identifies them) */
	char book[MAX_CHARS];  	/* Spells: the book's name, which identifies the book.
	                 	 * (The client's "sval" is really the item's colour,
	                 	 * so two books can share it.) */
};

typedef struct pad_hot_list pad_hot_list;
struct pad_hot_list
{
	cptr key;       	/* Config name */
	cptr title;
	u32b button;
	bool mod;       	/* Only with LB held (the modifier) */
	char item_cmd;  	/* Item lists: command that uses the items; 0 = spell list */
	char words[60]; 	/* Item lists: spells to offer in the browser */
	char item_words[60];	/* Item lists: only items named with these ("" = all) */
	cptr fallback;  	/* Keys a tap sends while nothing's been used yet ("" = browser) */
	bool enabled;
	pad_hot_entry recent;
	pad_hot_entry pin[PAD_HOT_PINS];
	int npins;
};

static pad_hot_list pad_hot[PAD_HOT_LISTS] =
{
	{ "rt",       "Attack spells",  PAD_RT,     FALSE, 0,   "",          "", "" },
	{ "rb",       "Utility spells", PAD_RB,     FALSE, 0,   "",          "", "" },
	{ "food",     "Food",           PAD_DLEFT,  TRUE,  'E', "Hunger",    "", "E" },
	{ "left",     "Potions",        PAD_DLEFT,  FALSE, 'q', "Cure,Heal", "", "q1" },
	{ "lb_right", "Scrolls",        PAD_DRIGHT, TRUE,  'r', "Identify,Recall,Detect", "", "" },
	{ "escape",   "Escapes",        PAD_DRIGHT, FALSE, 'r', "Phase,Teleport,Portal,Blink",
	                                                        "Phase,Teleport,Deep Descent", "r1" },
};

/* Order of the lists in the sidebar summary */
static const int pad_hot_strip_order[PAD_HOT_LISTS] = { 0, 1, 5, 3, 4, 2 };

static bool pad_hot_words_match(cptr name, cptr words);

/* Does list 'l' take the item in slot 'item'? (Escapes: only escape scrolls) */
static bool pad_hot_item_fits(int l, int item)
{
	if (!pad_hot[l].item_words[0]) return TRUE;
	return pad_hot_words_match(inventory_name[item], pad_hot[l].item_words);
}

int pad_hot_pin_list = -1;
bool pad_auto_aim = FALSE;
static int pad_hot_source = -1;	/* List being used: where "recent" goes */
static char pad_hot_owner[MAX_CHARS + 1];	/* Character the pins belong to */
static bool pad_hot_loaded = FALSE;
static bool pad_hot_strip_dirty = TRUE;	/* The sidebar summary needs redrawing */

static void pad_hot_init(void)
{
	int l;
	char name[40];

	pad_hot_enabled = conf_get_int("Controller", "hot_lists", 1) ? TRUE : FALSE;
	pad_hot_hold = conf_get_int("Controller", "hot_hold", pad_hot_hold);

	for (l = 0; l < PAD_HOT_LISTS; l++)
	{
		pad_hot_list *h = &pad_hot[l];

		strnfmt(name, sizeof(name), "hot_%s", h->key);
		h->enabled = conf_get_int("Controller", name, 1) ? TRUE : FALSE;
		if (!h->item_cmd) continue;

		{
			char def[2];
			cptr v;
			def[0] = h->item_cmd;
			def[1] = '\0';
			strnfmt(name, sizeof(name), "hot_%s_cmd", h->key);
			v = conf_get_string("Controller", name, def);
			if (v[0]) h->item_cmd = v[0];
		}
		strnfmt(name, sizeof(name), "hot_%s_spells", h->key);
		my_strcpy(h->words, conf_get_string("Controller", name, h->words), sizeof(h->words));
	}
}

/* The list for button 'b' (with LB held or not), or -1 */
static int pad_hot_for_button(u32b b, bool mod)
{
	int l;
	for (l = 0; l < PAD_HOT_LISTS; l++)
		if (pad_hot[l].enabled && pad_hot[l].button == b && pad_hot[l].mod == mod) return l;
	return -1;
}

/* The list was shown and has gone: ignore the button until it's released */
static void pad_hot_closed(void)
{
	if (pad_hot_state == HOT_OPEN) pad_hot_state = HOT_DONE;
}


/** Saving **/

static void pad_hot_section(char *buf, size_t len)
{
	strnfmt(buf, len, "Hotlist-%s", nick);
}

static void pad_hot_entry_str(const pad_hot_entry *e, char *buf, size_t len)
{
	if (e->kind == HOT_NONE) buf[0] = '\0';
	else strnfmt(buf, len, "%c %d %d %d %d %s%s%s", (e->kind == HOT_SPELL) ? 'S' : 'I',
		e->tval, e->sval, e->spell, (byte)e->cmd, e->name,
		e->book[0] ? "|" : "", e->book);
}

static void pad_hot_entry_parse(cptr s, pad_hot_entry *e)
{
	char k, rest[2 * MAX_CHARS + 2], *bar;
	int t, sv, sp, c, n = 0;
	size_t len;

	WIPE(e, pad_hot_entry);
	if (sscanf(s, "%c %d %d %d %d %n", &k, &t, &sv, &sp, &c, &n) < 5 || !n) return;
	if (k != 'S' && k != 'I') return;
	e->kind = (k == 'S') ? HOT_SPELL : HOT_ITEM;
	e->tval = (byte)t;
	e->sval = (byte)sv;
	e->spell = (s16b)sp;
	e->cmd = (char)c;

	/* "name|book" (older saves: just the name) */
	my_strcpy(rest, s + n, sizeof(rest));
	if ((bar = strchr(rest, '|')))
	{
		*bar = '\0';
		my_strcpy(e->book, bar + 1, sizeof(e->book));
	}
	my_strcpy(e->name, rest, sizeof(e->name));

	/* No trailing spaces (a cut-off name can end in one) */
	for (len = strlen(e->name); len && e->name[len - 1] == ' '; len--) e->name[len - 1] = '\0';
	for (len = strlen(e->book); len && e->book[len - 1] == ' '; len--) e->book[len - 1] = '\0';
}

static void pad_hot_save_key(int l, cptr suffix, const pad_hot_entry *e)
{
	char sec[MAX_CHARS + 16], key[40], val[2 * MAX_CHARS + 32];

	pad_hot_section(sec, sizeof(sec));
	strnfmt(key, sizeof(key), "%s%s", pad_hot[l].key, suffix);
	pad_hot_entry_str(e, val, sizeof(val));
	conf_set_string(sec, key, val);
}

static void pad_hot_save_pins(int l)
{
	int i;
	char suffix[8];
	pad_hot_entry none;

	WIPE(&none, pad_hot_entry);
	for (i = 0; i < PAD_HOT_PINS; i++)
	{
		strnfmt(suffix, sizeof(suffix), "%d", i + 1);
		pad_hot_save_key(l, suffix, (i < pad_hot[l].npins) ? &pad_hot[l].pin[i] : &none);
	}
	conf_save();
}

/* Load the pins of the current character (once, or when it changes) */
static void pad_hot_ensure(void)
{
	char sec[MAX_CHARS + 16], key[40];
	int l, i;

	if (pad_hot_loaded && !strcmp(pad_hot_owner, nick)) return;
	pad_hot_loaded = TRUE;
	my_strcpy(pad_hot_owner, nick, sizeof(pad_hot_owner));
	pad_hot_strip_dirty = TRUE;
	pad_hot_section(sec, sizeof(sec));

	for (l = 0; l < PAD_HOT_LISTS; l++)
	{
		pad_hot_list *h = &pad_hot[l];

		strnfmt(key, sizeof(key), "%s_last", h->key);
		pad_hot_entry_parse(conf_get_string(sec, key, ""), &h->recent);

		h->npins = 0;
		for (i = 0; i < PAD_HOT_PINS; i++)
		{
			strnfmt(key, sizeof(key), "%s%d", h->key, i + 1);
			pad_hot_entry_parse(conf_get_string(sec, key, ""), &h->pin[h->npins]);
			if (h->pin[h->npins].kind != HOT_NONE) h->npins++;
		}
	}
}


/** Entries **/

/*
 * The kind name of the item in pack slot 'slot': the name of one, without
 * "a"/"an"/a count in front or an inscription after ("Magic for
 * Beginners", "Ration of Food"). This is what tells two items of the same
 * type apart: the client's "sval" is really the item's colour, which
 * different books or potions can share.
 */
static void pad_hot_kind_name(int slot, char *buf, size_t len)
{
	cptr nm = (inventory_name_one && inventory_name_one[slot] && inventory_name_one[slot][0]) ?
		inventory_name_one[slot] : inventory_name[slot];
	char *brace;

	if (!strncmp(nm, "a ", 2)) nm += 2;
	else if (!strncmp(nm, "an ", 3)) nm += 3;
	else if (isdigit((unsigned char)nm[0]))
	{
		while (isdigit((unsigned char)*nm)) nm++;
		while (*nm == ' ') nm++;
	}
	my_strcpy(buf, nm, len);
	if ((brace = strstr(buf, " {"))) *brace = '\0';
}

/*
 * Do two item names match? Exactly, or, when the shorter is long (30+
 * letters), as a cut-off start of the longer: names used to be kept in 40
 * bytes, and the config file reads back at most 100 per entry, so saved
 * names can be cut short ("Book of Magic Spells [Magic for Beginne").
 */
static bool pad_hot_names_match(cptr a, cptr b)
{
	size_t la = strlen(a), lb = strlen(b), n = MIN(la, lb);
	if (la == lb) return !strcmp(a, b);
	if (n < 30) return FALSE;
	return !strncmp(a, b, n);
}

/* Is the item in 'slot' the one entry 'e' means (its book or item)? By
 * name; entries saved before names were kept fall back to type+colour. */
static bool pad_hot_slot_is(const pad_hot_entry *e, int slot)
{
	char nm[80];
	cptr want = (e->kind == HOT_SPELL) ? e->book : e->name;

	if (!inventory[slot].tval || inventory[slot].tval != e->tval) return FALSE;
	if (!want[0]) return (inventory[slot].sval == e->sval);
	pad_hot_kind_name(slot, nm, sizeof(nm));
	return pad_hot_names_match(nm, want);
}

static bool pad_hot_same(const pad_hot_entry *a, const pad_hot_entry *b)
{
	if (a->kind != b->kind || a->kind == HOT_NONE) return FALSE;
	if (a->tval != b->tval) return FALSE;
	if (a->kind == HOT_SPELL)
	{
		if (a->spell != b->spell) return FALSE;
		if (a->book[0] && b->book[0]) return pad_hot_names_match(a->book, b->book);
		return (a->sval == b->sval);
	}
	if (a->cmd != b->cmd) return FALSE;
	if (a->name[0] && b->name[0]) return pad_hot_names_match(a->name, b->name);
	return (a->sval == b->sval);
}

static int pad_hot_find_pin(int l, const pad_hot_entry *e)
{
	int i;
	for (i = 0; i < pad_hot[l].npins; i++)
		if (pad_hot_same(&pad_hot[l].pin[i], e)) return i;
	return -1;
}

/* Inventory slot of the entry's spellbook, or -1 */
static int pad_hot_find_book(const pad_hot_entry *e)
{
	int i;
	for (i = 0; i < INVEN_WIELD && i < 26; i++)
		if (pad_hot_slot_is(e, i)) return i;
	return -1;
}

/* Inventory slot of the entry's item (that its command accepts), or -1 */
static int pad_hot_find_item(const pad_hot_entry *e, int *count)
{
	int i, first = -1, cmd = pad_find_cmd(e->cmd);

	if (count) *count = 0;
	for (i = 0; i < INVEN_WIELD; i++)
	{
		if (!pad_hot_slot_is(e, i)) continue;
		if (cmd >= 0 && !command_tester_okay(cmd, i)) continue;
		if (first < 0) first = i;
		if (count) *count += inventory[i].number;
	}
	return first;
}

/* Spell lines look like "  a) Name<padding to 30>Lv Mana Fail" */
static void pad_spell_name(int book, int spell, char *buf, size_t len)
{
	cptr line = spell_info[book][spell % SPELL_PROJECTED];
	size_t n;

	buf[0] = '\0';
	if (strlen(line) <= 5) return;
	my_strcpy(buf, line + 5, MIN(len, 31));
	for (n = strlen(buf); n > 0 && buf[n - 1] == ' '; n--) buf[n - 1] = '\0';
}

static int pad_spell_mana(int book, int spell)
{
	cptr line = spell_info[book][spell % SPELL_PROJECTED];
	int lv, mana;

	if (strlen(line) <= 35) return -1;
	if (sscanf(line + 35, "%d %d", &lv, &mana) != 2) return -1;
	return mana;
}

static bool pad_spell_known(int book, int spell)
{
	byte f = spell_flag[book * SPELLS_PER_BOOK + (spell % SPELL_PROJECTED)];
	if (spell_info[book][spell % SPELL_PROJECTED][0] == '\0') return FALSE;
	return ((f & PY_SPELL_LEARNED) && !(f & PY_SPELL_FORGOTTEN)) ? TRUE : FALSE;
}

static bool pad_hot_make_spell(pad_hot_entry *e, int book, int spell)
{
	WIPE(e, pad_hot_entry);
	if (book < 0 || book >= INVEN_WIELD || book >= 26 || !inventory[book].tval) return FALSE;
	if (spell < 0 || (spell % SPELL_PROJECTED) >= SPELLS_PER_BOOK) return FALSE;
	e->kind = HOT_SPELL;
	e->tval = inventory[book].tval;
	e->sval = inventory[book].sval;
	e->spell = (s16b)spell;
	e->cmd = cmd_cast_key();
	pad_spell_name(book, spell, e->name, sizeof(e->name));
	pad_hot_kind_name(book, e->book, sizeof(e->book));
	return TRUE;
}

static bool pad_hot_make_item(pad_hot_entry *e, char cmd, int item)
{
	WIPE(e, pad_hot_entry);
	if (item < 0 || item >= INVEN_WIELD || !inventory[item].tval) return FALSE;
	e->kind = HOT_ITEM;
	e->tval = inventory[item].tval;
	e->sval = inventory[item].sval;
	e->cmd = cmd;
	pad_hot_kind_name(item, e->name, sizeof(e->name));
	return TRUE;
}

/* Name, a short note (mana, count or why not) and whether it can be used now */
static bool pad_hot_describe(const pad_hot_entry *e, char *name, size_t len,
	char *info, size_t ilen)
{
	info[0] = '\0';
	my_strcpy(name, e->name, len);

	if (e->kind == HOT_SPELL)
	{
		int book = pad_hot_find_book(e), mana;

		if (book < 0)
		{
			my_strcpy(info, "no book", ilen);
			return FALSE;
		}
		pad_spell_name(book, e->spell, name, len);
		if (!name[0]) my_strcpy(name, e->name, len);
		if (e->spell >= SPELL_PROJECTED) my_strcat(name, " (ally)", len);
		if (!pad_spell_known(book, e->spell))
		{
			my_strcpy(info, "unknown", ilen);
			return FALSE;
		}
		mana = pad_spell_mana(book, e->spell);
		if (mana >= 0) strnfmt(info, ilen, "%dsp", mana);
		return (mana < 0 || mana <= p_ptr->csp) ? TRUE : FALSE;
	}

	if (e->kind == HOT_ITEM)
	{
		int count;

		if (pad_hot_find_item(e, &count) < 0)
		{
			my_strcpy(info, "none", ilen);
			return FALSE;
		}
		strnfmt(info, ilen, "x%d", count);
		return TRUE;
	}

	return FALSE;
}

/* Rumble: a light tick when something is pinned or unpinned, a longer
 * buzz when a hot-list entry can't be used */
#define PAD_BUZZ_PIN	20000, 60
#define PAD_BUZZ_NO 	45000, 200

static void pad_hot_buzz(int strength, int ms)
{
	if (pad_rumble_hook) pad_rumble_hook(strength, ms);
}

/* The sidebar summary (pad_hot_draw_strip) needs redrawing */

/* Pin the entry to list 'l', or unpin it if it's pinned already */
static void pad_hot_toggle(int l, const pad_hot_entry *e)
{
	pad_hot_list *h = &pad_hot[l];
	int i = pad_hot_find_pin(l, e);

	if (e->kind == HOT_NONE) return;

	if (i >= 0)
	{
		for (; i < h->npins - 1; i++) h->pin[i] = h->pin[i + 1];
		h->npins--;
		WIPE(&h->pin[h->npins], pad_hot_entry);
		c_msg_print(format("Unpinned %s from %s.", e->name, h->title));
		pad_hot_buzz(PAD_BUZZ_PIN);
	}
	else if (h->npins >= PAD_HOT_PINS)
	{
		c_msg_print(format("%s is full (%d). Unpin one first.", h->title, PAD_HOT_PINS));
		pad_hot_buzz(PAD_BUZZ_NO);
		return;
	}
	else
	{
		h->pin[h->npins++] = *e;
		c_msg_print(format("Pinned %s to %s (%d/%d).", e->name, h->title,
			h->npins, PAD_HOT_PINS));
		pad_hot_buzz(PAD_BUZZ_PIN);
	}
	pad_hot_save_pins(l);
}

static void pad_hot_set_recent(int l, const pad_hot_entry *e)
{
	if (pad_hot_same(&pad_hot[l].recent, e)) return;
	pad_hot[l].recent = *e;
	pad_hot_save_key(l, "_last", e);
	pad_hot_strip_dirty = TRUE;
}

/*
 * Spells you aim that don't hurt anything: they go on the utility list,
 * never auto-aim at a monster (you pick the direction), and don't become
 * the spell cast again (#43, #44). Matched in the spell list line.
 */
static cptr pad_utility_spells[] =
{
	"Stone to Mud", "Teleport Other", "Spear of Light", "Confuse Monster",
	"Sleep Monster", "Slow Monster", "Scare Monster", "Polymorph Other",
	"Trap/Door Destruction", "Door Destruction", "Unbarring Ways",
	"Turn Undead", NULL
};

/* Does the spell with this spell list line hurt what it's aimed at? */
bool pad_spell_attacks(cptr info)
{
	int i;
	if (!info || !info[0]) return FALSE;
	for (i = 0; pad_utility_spells[i]; i++)
		if (my_stristr(info, pad_utility_spells[i])) return FALSE;
	return TRUE;
}

void pad_hot_note(byte cmd, int item, int spell, bool aimed)
{
	custom_command_type *cc_ptr;
	pad_hot_entry e;
	int l;

	if (!pad_hot_enabled || cmd >= custom_commands) return;
	if (item < 0 || item >= INVEN_WIELD) return;
	pad_hot_ensure();
	cc_ptr = &custom_command[cmd];

	if (spell >= 0)
	{
		/* Casting only (not studying) */
		if (cc_ptr->m_catch != cmd_cast_key()) return;
		if (!pad_hot_make_spell(&e, item, spell)) return;

		/* Used from a list: that list. Otherwise attack or utility. */
		l = (pad_hot_source >= 0) ? pad_hot_source : (aimed ? HOT_RT : HOT_RB);
		pad_hot_set_recent(l, &e);
		return;
	}

	/* Items: the lists that use that command */
	for (l = 0; l < PAD_HOT_LISTS; l++)
	{
		if (!pad_hot[l].item_cmd || pad_hot[l].item_cmd != cc_ptr->m_catch) continue;
		if (!pad_hot_item_fits(l, item)) continue;
		if (pad_hot_source >= 0 && pad_hot_source != l) continue;
		if (!pad_hot_make_item(&e, cc_ptr->m_catch, item)) return;
		pad_hot_set_recent(l, &e);
	}
}

void pad_hot_pin_spell(int book, int spell)
{
	pad_hot_entry e;

	if (pad_hot_pin_list < 0) return;
	pad_hot_ensure();
	if (!pad_hot_make_spell(&e, book, spell)) return;
	pad_hot_toggle(pad_hot_pin_list, &e);
}

bool pad_hot_spell_pinned(int book, int spell)
{
	pad_hot_entry e;

	if (pad_hot_pin_list < 0) return FALSE;
	pad_hot_ensure();
	if (!pad_hot_make_spell(&e, book, spell)) return FALSE;
	return (pad_hot_find_pin(pad_hot_pin_list, &e) >= 0);
}


/** Using entries **/

static void pad_hot_use(int l, const pad_hot_entry *entry)
{
	pad_hot_entry e = *entry;	/* "recent" may change while it's used */
	int cmd, slot;

	if (e.kind == HOT_SPELL)
	{
		slot = pad_hot_find_book(&e);
		if (slot < 0)
		{
			c_msg_print(format("You don't have the book for %s.", e.name));
			pad_hot_buzz(PAD_BUZZ_NO);
			return;
		}
		if (!pad_spell_known(slot, e.spell))
		{
			c_msg_print(format("You can't cast %s.", e.name));
			pad_hot_buzz(PAD_BUZZ_NO);
			return;
		}
		cmd = pad_find_cmd(cmd_cast_key());
		if (cmd < 0) return;

		/* The book and spell are chosen already; an attack spell aims at
		 * the closest monster (you aim the others, like Stone to Mud, and
		 * pick the ally for a spell on an ally) */
		pad_preselect_item = slot;
		spellcasting_spell = e.spell;
		pad_auto_aim = (e.spell < SPELL_PROJECTED && pad_spell_attacks(spell_info[slot][e.spell]));
	}
	else if (e.kind == HOT_ITEM)
	{
		cmd = pad_find_cmd(e.cmd);
		slot = pad_hot_find_item(&e, NULL);
		if (cmd < 0) return;
		if (slot < 0)
		{
			c_msg_print(format("You have no %s.", e.name));
			pad_hot_buzz(PAD_BUZZ_NO);
			return;
		}
		pad_preselect_item = slot;
	}
	else return;

	pad_hot_source = l;
	command_cmd = custom_command[cmd].m_catch;
	cmd_custom((byte)cmd);

	pad_hot_source = -1;
	pad_preselect_item = PAD_NO_ITEM;
	spellcasting_spell = -1;
	pad_auto_aim = FALSE;
}


/** The list and the item browser **/

typedef struct pad_hot_row pad_hot_row;
struct pad_hot_row
{
	pad_hot_entry e;
	bool recent;	/* The "last used" row */
	int pin;    	/* Pin number, or -1 */
	bool more;  	/* "Browse..." row */
};

/* Rows of a hot list: most recent, pins, then "Browse..." */
static int pad_hot_rows_list(int l, pad_hot_row *rows)
{
	pad_hot_list *h = &pad_hot[l];
	int i, n = 0;

	if (h->recent.kind != HOT_NONE)
	{
		WIPE(&rows[n], pad_hot_row);
		rows[n].e = h->recent;
		rows[n].recent = TRUE;
		rows[n].pin = -1;
		n++;
	}
	for (i = 0; i < h->npins; i++)
	{
		WIPE(&rows[n], pad_hot_row);
		rows[n].e = h->pin[i];
		rows[n].pin = i;
		n++;
	}
	WIPE(&rows[n], pad_hot_row);
	rows[n].pin = -1;
	rows[n].more = TRUE;
	n++;
	return n;
}

static bool pad_hot_words_match(cptr name, cptr words)
{
	char buf[60], *w, *next;

	if (!words[0]) return FALSE;
	my_strcpy(buf, words, sizeof(buf));
	for (w = buf; w && *w; w = next)
	{
		next = strchr(w, ',');
		if (next) *next++ = '\0';
		while (*w == ' ') w++;
		if (*w && my_stristr(name, w)) return TRUE;
	}
	return FALSE;
}

/* Rows of an item list's browser: the items, matching spells, "Other spells..." */
static int pad_hot_rows_browse(int l, pad_hot_row *rows)
{
	pad_hot_list *h = &pad_hot[l];
	int i, j, s, n = 0, cmd = pad_find_cmd(h->item_cmd);
	bool books = FALSE;
	pad_hot_entry e;
	char nm[40];

	/* Items the command accepts, one row per kind */
	for (i = 0; cmd >= 0 && i < INVEN_WIELD && n < PAD_HOT_ROWS - 1; i++)
	{
		if (!inventory[i].tval || !command_tester_okay(cmd, i)) continue;
		if (!pad_hot_item_fits(l, i)) continue;
		if (!pad_hot_make_item(&e, h->item_cmd, i)) continue;
		for (j = 0; j < n; j++) if (pad_hot_same(&rows[j].e, &e)) break;
		if (j < n) continue;
		WIPE(&rows[n], pad_hot_row);
		rows[n].e = e;
		rows[n].pin = -1;
		n++;
	}

	/* Known spells whose names match */
	for (i = 0; i < INVEN_WIELD && i < 26; i++)
	{
		if (!inventory[i].tval || inventory[i].tval != c_info[pclass].spell_book) continue;
		books = TRUE;
		for (s = 0; s < SPELLS_PER_BOOK && n < PAD_HOT_ROWS - 1; s++)
		{
			if (spell_info[i][s][0] == '\0') break;
			if (!pad_spell_known(i, s)) continue;
			pad_spell_name(i, s, nm, sizeof(nm));
			if (!pad_hot_words_match(nm, h->words)) continue;
			if (!pad_hot_make_spell(&e, i, s)) continue;
			for (j = 0; j < n; j++) if (pad_hot_same(&rows[j].e, &e)) break;
			if (j < n) continue;
			WIPE(&rows[n], pad_hot_row);
			rows[n].e = e;
			rows[n].pin = -1;
			n++;
		}
	}

	if (books)
	{
		WIPE(&rows[n], pad_hot_row);
		rows[n].pin = -1;
		rows[n].more = TRUE;
		n++;
	}
	return n;
}

/*
 * The keyboard key of a row, shown in front of it: in a hot list 0 for the
 * most recent entry and 1-6 for the pins (matching their numbers); in a
 * browser letters (not x or y). The "browse"/"other spells" row is x.
 * 0 if the row has no key.
 */
static char pad_hot_row_key(pad_hot_row *rows, int i, bool browse)
{
	static const char letters[] = "abcdefghijklmnopqrstuvwzABCDEFGHIJKLMNOPQRSTUVWZ";
	int j, k = 0;

	if (rows[i].more) return 'x';
	if (!browse) return rows[i].recent ? '0' : (char)('1' + rows[i].pin);
	for (j = 0; j < i; j++) if (!rows[j].more) k++;
	return (k < (int)sizeof(letters) - 1) ? letters[k] : 0;
}

static void pad_hot_draw(int l, bool browse, pad_hot_row *rows, int n, int cur,
	int x, int y, int w)
{
	pad_hot_list *h = &pad_hot[l];
	char title[80], name[40], info[16], label[8], line[80];
	int i;

	window_make(x, y, x + w, y + n + 4);
	strnfmt(title, sizeof(title), "%s%s", h->title, browse ? ": all" : "");
	Term_putstr(x + 2, y + 1, w - 3, TERM_YELLOW, title);

	for (i = 0; i < n; i++)
	{
		pad_hot_row *r = &rows[i];
		bool ok = TRUE;
		byte attr;

		if (r->more)
		{
			if (browse) my_strcpy(name, "Other spells...", sizeof(name));
			else if (h->item_cmd) my_strcpy(name, "Browse...", sizeof(name));
			else my_strcpy(name, "All spells...", sizeof(name));
			info[0] = '\0';
			label[0] = '\0';
		}
		else
		{
			ok = pad_hot_describe(&r->e, name, sizeof(name), info, sizeof(info));
			if (browse) my_strcpy(label, (pad_hot_find_pin(l, &r->e) >= 0) ? "+" : "", sizeof(label));
			else if (r->recent) my_strcpy(label, "Last", sizeof(label));
			else label[0] = '\0';	/* The key is the pin's number */
		}

		attr = ok ? TERM_WHITE : TERM_L_DARK;
		if (i == cur) attr = TERM_L_BLUE;
		{
			char key = pad_hot_row_key(rows, i, browse);
			strnfmt(line, sizeof(line), "%c %c%c %-4s %-*.*s %7s", (i == cur) ? '>' : ' ',
				key ? key : ' ', key ? ')' : ' ', label, w - 21, w - 21, name, info);
		}
		Term_putstr(x + 2, y + 2 + i, w - 3, attr, line);
	}

	Term_putstr(x + 2, y + 2 + n, w - 3, TERM_SLATE,
		browse ? "A or key: use  Y/y: pin/unpin  B: back" :
		         "Release/A or key: use  Stick: choose");
	Term_putstr(x + 2, y + 3 + n, w - 3, TERM_SLATE,
		browse ? "x: other spells" : "Y/y: pin  X/x: all  B: cancel");
}

/*
 * Show a hot list (or an item list's browser). Returns the chosen row in
 * *out and its index, -1 if cancelled, or -2 for X (open the browser).
 */
static int pad_hot_menu(int l, bool browse, pad_hot_row *out)
{
	pad_hot_row rows[PAD_HOT_ROWS];
	int n, cur = 0, result = -1, old_ctx, x, y = 1, w = 46;
	char k;

	n = browse ? pad_hot_rows_browse(l, rows) : pad_hot_rows_list(l, rows);
	if (!n)
	{
		c_msg_print(format("You have nothing for %s.", pad_hot[l].title));
		return -1;
	}

	if (w > Term->wid - 2) w = Term->wid - 2;
	x = Term->wid - w - 1;

	Term_save();
	if (!screen_icky)
	{
		section_icky_row = y + n + 5;
		section_icky_col = -w - 2;
	}
	old_ctx = pad_set_ctx(PAD_CTX_HOT);

	while (TRUE)
	{
		if (cur >= n) cur = n - 1;
		if (cur < 0) cur = 0;

		Term_load();
		Term_save();
		pad_hot_draw(l, browse, rows, n, cur, x, y, w);
		Term_fresh();

		k = inkey();

		if (k == PAD_KEY_UP) cur = (cur + n - 1) % n;
		else if (k == PAD_KEY_DOWN) cur = (cur + 1) % n;
		else if (k == PAD_KEY_JUMP) cur = pad_jump_index(n);
		else if (k == PAD_KEY_SELECT || k == '\r' || k == '\n' || k == ' ')
		{
			result = cur;
			break;
		}
		else if (k == ESCAPE) break;
		else if ((k == PAD_KEY_HOTBROWSE || k == 'X') && !browse)
		{
			result = -2;
			break;
		}
		else if ((k != 'y' && k != 'Y' && pad_menu_key_ok(k)) || isdigit((unsigned char)k))
		{
			/* A row's key (shown in front of it) uses that row */
			int i;
			for (i = 0; i < n; i++) if (pad_hot_row_key(rows, i, browse) == k) break;
			if (i < n)
			{
				result = i;
				break;
			}
		}
		else if (k == PAD_KEY_PIN || k == 'y' || k == 'Y')
		{
			if (rows[cur].more) continue;
			pad_hot_toggle(l, &rows[cur].e);
			if (!browse)
			{
				pad_hot_entry was = rows[cur].e;
				int i;
				n = pad_hot_rows_list(l, rows);
				/* Stay on the same entry if it's still listed */
				for (i = 0; i < n; i++)
					if (pad_hot_same(&rows[i].e, &was)) { cur = i; break; }
				if (!screen_icky) section_icky_row = y + n + 5;
			}
		}
	}

	pad_set_ctx(old_ctx);
	Term_load();
	section_icky_row = section_icky_col = 0;

	if (result >= 0) *out = rows[result];
	return result;
}

/* The full spell list; Y pins to list 'l' */
static void pad_hot_spell_browser(int l)
{
	int cmd = pad_find_cmd(cmd_cast_key());

	if (cmd < 0) return;
	pad_hot_pin_list = l;
	pad_hot_source = l;
	command_cmd = custom_command[cmd].m_catch;
	cmd_custom((byte)cmd);
	pad_hot_pin_list = -1;
	pad_hot_source = -1;
}

static void pad_hot_browse(int l)
{
	pad_hot_row row;

	if (!pad_hot[l].item_cmd)
	{
		pad_hot_spell_browser(l);
		return;
	}
	if (pad_hot_menu(l, TRUE, &row) < 0) return;
	if (row.more) pad_hot_spell_browser(l);
	else pad_hot_use(l, &row.e);
}

void pad_hot_command(char key)
{
	int l = pad_hot_key_list, r;
	pad_hot_row row;

	if (l < 0 || l >= PAD_HOT_LISTS)
	{
		pad_hot_closed();
		return;
	}
	pad_hot_ensure();

	/* Tap: the most recent entry; with none yet, the list's old quick-slot
	 * (fallback, e.g. Phase Door) or else the browser */
	if (key == PAD_KEY_HOTTAP)
	{
		if (pad_hot[l].recent.kind != HOT_NONE) pad_hot_use(l, &pad_hot[l].recent);
		else if (pad_hot[l].fallback[0]) pad_keys(pad_hot[l].fallback);	/* e.g. the @r1 Phase Door */
		else pad_hot_browse(l);
		return;
	}

	if (key == PAD_KEY_HOTBROWSE)
	{
		pad_hot_browse(l);
		return;
	}

	/* Held: the list */
	r = pad_hot_menu(l, FALSE, &row);
	pad_hot_closed();
	if (r == -2 || (r >= 0 && row.more)) pad_hot_browse(l);
	else if (r >= 0) pad_hot_use(l, &row.e);
}


/** Pinning from the item menu (Y) **/

/* Short button names, for menu labels and the sidebar */
static cptr pad_hot_btn_name[PAD_HOT_LISTS] = { "RT", "RB", "L<", "D<", "L>", "D>" };

/*
 * Add the hot-list actions for 'item' to an item menu: "Pin to/Unpin from"
 * for the item lists that take it, and "Pin spells" for a spellbook of your
 * class (opens the spell browser for that list). Returns the new count.
 */
static int pad_hot_item_actions(int item, int *cmds, cptr *names, int n, int max)
{
	static char labels[PAD_HOT_LISTS][48];
	pad_hot_entry e;
	int l, cmd;

	if (!pad_hot_enabled || item < 0 || item >= INVEN_WIELD || !inventory[item].tval) return n;
	pad_hot_ensure();

	for (l = 0; l < PAD_HOT_LISTS && n < max - 1; l++)
	{
		pad_hot_list *h = &pad_hot[l];
		if (!h->enabled) continue;

		if (h->item_cmd)
		{
			cmd = pad_find_cmd(h->item_cmd);
			if (cmd < 0 || !command_tester_okay(cmd, item)) continue;
			if (!pad_hot_item_fits(l, item)) continue;
			if (!pad_hot_make_item(&e, h->item_cmd, item)) continue;
			strnfmt(labels[l], sizeof(labels[l]), "%s %s list (%s)",
				(pad_hot_find_pin(l, &e) >= 0) ? "Unpin from" : "Pin to", h->title, pad_hot_btn_name[l]);
			cmds[n] = PAD_ACT_HOT + l;
		}
		else
		{
			if (inventory[item].tval != c_info[pclass].spell_book) continue;
			strnfmt(labels[l], sizeof(labels[l]), "Pin spells: %s (%s)", h->title, pad_hot_btn_name[l]);
			cmds[n] = PAD_ACT_HOT_SPELLS + l;
		}
		names[n++] = labels[l];
	}
	return n;
}

static void pad_hot_item_action_run(int act, int item)
{
	pad_hot_entry e;
	int l;

	if (act >= PAD_ACT_HOT_SPELLS)
	{
		/* The spell browser for that list, with this book */
		l = act - PAD_ACT_HOT_SPELLS;
		if (l < 0 || l >= PAD_HOT_LISTS) return;
		pad_preselect_item = item;
		pad_hot_spell_browser(l);
		pad_preselect_item = PAD_NO_ITEM;
		return;
	}

	l = act - PAD_ACT_HOT;
	if (l < 0 || l >= PAD_HOT_LISTS || !pad_hot[l].item_cmd) return;
	pad_hot_ensure();
	if (pad_hot_make_item(&e, pad_hot[l].item_cmd, item)) pad_hot_toggle(l, &e);
}


/** Sidebar summary: what a tap of each button will use **/

#define PAD_STRIP_ROW	24	/* Below the sidebar's last line (stun, row 22) */
#define PAD_STRIP_WID	12	/* The sidebar is 13 columns, with a gap */

/* One line of the summary, e.g. "RT Magic Mis", and whether it's usable */
static bool pad_hot_strip_line(int l, char *buf, size_t len)
{
	pad_hot_entry *e = &pad_hot[l].recent;
	char name[40], info[16];
	bool ok = TRUE;

	if (e->kind == HOT_NONE) my_strcpy(name, "-", sizeof(name));
	else ok = pad_hot_describe(e, name, sizeof(name), info, sizeof(info));
	strnfmt(buf, len, "%-2s %-*.*s", pad_hot_btn_name[l], PAD_STRIP_WID - 3, PAD_STRIP_WID - 3, name);
	return ok;
}

/*
 * Draw the summary in the sidebar (when the window is tall enough, a
 * controller is in use and nothing covers it). 'force': something else was
 * redrawn, so draw it even if it hasn't changed.
 */
void pad_hot_redraw_strip(bool force)
{
	char buf[40];
	int i, l, row = PAD_STRIP_ROW;

	if (!pad_hot_enabled || !pad_used) return;
	if (!force && !pad_hot_strip_dirty) return;
	if (Term->hgt < PAD_STRIP_ROW + PAD_HOT_LISTS + 2) return;
	if (!(window_flag[0] & PW_PLAYER_2)) return;
	if (screen_icky && !section_icky_row) return;
	if (row < section_icky_row) return;	/* A menu is over it */

	pad_hot_ensure();
	for (i = 0; i < PAD_HOT_LISTS; i++)
	{
		bool ok;
		l = pad_hot_strip_order[i];
		if (!pad_hot[l].enabled) continue;
		ok = pad_hot_strip_line(l, buf, sizeof(buf));
		Term_putstr(0, row++, PAD_STRIP_WID, ok ? TERM_WHITE : TERM_L_DARK, buf);
	}
	pad_hot_strip_dirty = FALSE;
}
