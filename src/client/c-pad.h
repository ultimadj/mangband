/* File: c-pad.h */
/* Purpose: Game controller (gamepad) support, platform independent part */

#ifndef INCLUDED_C_PAD_H
#define INCLUDED_C_PAD_H

/*
 * Reserved key codes injected by the controller layer.
 * They sit in a range no keyboard or server command uses.
 */
#define PAD_KEY_UP      '\x90'	/* Move a prompt cursor up */
#define PAD_KEY_DOWN    '\x91'	/* Move a prompt cursor down */
#define PAD_KEY_LEFT    '\x92'	/* Move a prompt cursor left */
#define PAD_KEY_RIGHT   '\x93'	/* Move a prompt cursor right */
#define PAD_KEY_SELECT  '\x94'	/* Choose the entry under the cursor */
#define PAD_KEY_ITEMS   '\x95'	/* Open the item action menu */
#define PAD_KEY_CMDS    '\x96'	/* Open the command menu (with voice) */
#define PAD_KEY_VOICE   '\x97'	/* A voice phrase is waiting */
#define PAD_KEY_RECAST  '\x98'	/* Cast the last spell again */
#define PAD_KEY_CAST    '\x99'	/* Cast a spell or prayer (by class) */
#define PAD_KEY_JUMP    '\x9A'	/* Lists: jump to row pad_jump_index() */
#define PAD_KEY_HOT     '\x9B'	/* Hot list held: show it */
#define PAD_KEY_HOTTAP  '\x9C'	/* Hot list tapped: use its most recent entry */
#define PAD_KEY_HOTBROWSE '\x9D'	/* Hot list + X: open its full browser */
#define PAD_KEY_PIN     '\x9E'	/* Pin/unpin the entry under the cursor (Y) */

#define is_pad_key(K) \
	((byte)(K) >= (byte)PAD_KEY_UP && (byte)(K) <= (byte)PAD_KEY_PIN)

/*
 * Input contexts: what kind of prompt is waiting for input.
 * Each prompt sets its context and restores the old one on exit.
 */
enum
{
	PAD_CTX_NONE = 0,	/* Unknown prompt, "-more-", any key */
	PAD_CTX_PLAY,   	/* Main game, waiting for a command */
	PAD_CTX_MENU,   	/* A list menu (ui.c) */
	PAD_CTX_ITEM,   	/* "Which item?" */
	PAD_CTX_SPELL,  	/* "Which spell?" */
	PAD_CTX_DIR,    	/* "Which direction?" */
	PAD_CTX_TARGET, 	/* Targeting / looking */
	PAD_CTX_YESNO,  	/* [y/n] question */
	PAD_CTX_QTY,    	/* "How many?" */
	PAD_CTX_TEXT,   	/* Text entry */
	PAD_CTX_INTERACT,	/* Server-driven screen (help, DM menu...) */
	PAD_CTX_STORE,  	/* Shop, waiting for a command */
	PAD_CTX_STOCK,  	/* Shop, "Which item?" */
	PAD_CTX_HOT     	/* A hot list, or a hot list's item browser */
};

/* Buttons, as reported by the platform layer */
#define PAD_A       0x0001
#define PAD_B       0x0002
#define PAD_X       0x0004
#define PAD_Y       0x0008
#define PAD_LB      0x0010
#define PAD_RB      0x0020
#define PAD_BACK    0x0040
#define PAD_START   0x0080
#define PAD_L3      0x0100
#define PAD_R3      0x0200
#define PAD_DUP     0x0400
#define PAD_DDOWN   0x0800
#define PAD_DLEFT   0x1000
#define PAD_DRIGHT  0x2000
#define PAD_LT      0x4000
#define PAD_RT      0x8000

/* "No item" for pad_preselect_item */
#define PAD_NO_ITEM (-999)

/* Current input context */
extern int pad_ctx;

/* Item chosen in advance by the item action menu (or PAD_NO_ITEM) */
extern int pad_preselect_item;

/* Set by the prompts while a controller cursor is being shown */
extern bool pad_used;

/* Set the input context, returning the old one */
extern int pad_set_ctx(int ctx);

/* Platform layer: called ~60 times a second with the controller state.
 * "ldir"/"rdir" are keypad directions (1-9, 5 = centered) of the sticks. */
extern void pad_update(u32b buttons, int ldir, int rdir, int rfrac, u32b now_ms);
/* Lists: the row the right stick points at (clockwise from the top) */
extern int pad_jump_index(int count);

/* Platform layer: the controller was disconnected */
extern void pad_release(void);

/* Platform layer: a voice phrase was recognized */
extern void pad_voice_heard(const char *phrase);

/* Prompts: fetch the last voice phrase (after PAD_KEY_VOICE) */
extern bool pad_voice_take(char *buf, int len);

/* Optional platform hooks */
extern void (*pad_rumble_hook)(int strength, int ms);
extern bool (*pad_voice_listen_hook)(const char **phrases, int num);
extern void (*pad_voice_stop_hook)(void);

/* Load button bindings from the config file */
extern void pad_init(void);

/* Item action menu (Y button) */
extern void pad_item_menu(void);

/* Item menu: extra rows after the items in the "Use which item?" list
 * (the pack mule's commands). c_get_item draws them and, when one is
 * chosen, sets pad_item_extra_chosen and returns no item. */
#define PAD_ITEM_EXTRA_MAX 16

/* The pack mule's menu (all its commands) */
extern void pad_mule_menu(void);

/* A command prompt that is a menu ("Title|Option|Option..."): show it,
 * return the option chosen (1 = first), or 0 */
extern int pad_choose_option(cptr prompt);
extern cptr pad_item_extra[PAD_ITEM_EXTRA_MAX];
extern int pad_item_extra_n;
extern int pad_item_extra_chosen;

/* Command menu with voice search (Start button), in c-cmd0.c */
extern char do_cmd_voice_menu(void);

/*
 * Hot lists: hold RT, RB, D-pad right or D-pad left for a list of the most
 * recent entry plus pinned ones; tap to use the most recent one.
 */

/* Run a PAD_KEY_HOT, PAD_KEY_HOTTAP or PAD_KEY_HOTBROWSE key (c-cmd.c) */
extern void pad_hot_command(char key);

/* Sidebar summary of what a tap of each hot-list button will use
 * (c-init.c flush_updates). 'force': redraw even if unchanged. */
extern void pad_hot_redraw_strip(bool force);

/* Browsers: the list that Y pins to, or -1 */
extern int pad_hot_pin_list;

/* Spell browser: Y on spell 'spell' of the book in inventory slot 'book' */
extern void pad_hot_pin_spell(int book, int spell);

/* Spell browser: is that spell pinned to pad_hot_pin_list? */
extern bool pad_hot_spell_pinned(int book, int spell);

/* A command was sent (cmd_custom): remember it as a list's most recent
 * entry. 'spell' is -1 for item commands. */
extern void pad_hot_note(byte cmd, int item, int spell, bool aimed);
extern bool pad_spell_attacks(cptr info);

/* Hot-list casts aim at the closest monster without asking (c_get_dir) */
extern bool pad_auto_aim;

/* Cast the last spell again; the cast/pray key for this class (c-cmd.c) */
extern bool cmd_cast_again(void);
extern char cmd_cast_key(void);

#endif /* INCLUDED_C_PAD_H */
