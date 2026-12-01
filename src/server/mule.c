/* File: mule.c */
/* Purpose: the pack mule.
 *
 * Buy a mule in town (Ctrl-L): a basic mule sells, a smart mule also
 * identifies, a fast mule travels in half the time, and an assistant is
 * smart and fast, picks up what you walk over, and heads off by itself
 * when its pack is nearly full. Trade up by paying the difference. Give it
 * items from your pack (to sell, or to
 * identify and then sell), gold for its pouch, and a black market shopping
 * list, then send it to town. It travels from your depth, spends some time
 * in town, and comes back to wherever you are:
 *   - in town it pays the Alchemist's price for a Scroll of Identify from
 *     its pouch for each item marked "identify", sells each item to the
 *     store that pays most (never under your floor price), and buys what's
 *     on your list from the black market with its pouch (only while there);
 *   - on each leg it can be ambushed, more often the deeper you are: it
 *     loses an item or some gold, or is killed with everything it carries;
 *   - back with you it hands over the gold and the items it brought back
 *     (bought, too good to sell, or not worth your floor price).
 * An assistant with auto-loot on, while it's with you, picks up weapons,
 * armour and unknown potions/scrolls/devices/jewellery you walk over,
 * marked to identify then sell (special items come back to you).
 *
 * Trip times count only while you're in the game. The rules (times, odds,
 * best offer, floor, loot filter) are in mule-rules.h.
 */

#include "mangband.h"
#include "mule-rules.h"

/* The stores, as the mule names them (store_mule_offer's 0-6) */
static cptr mule_store_name[7] =
{
	"General Store", "Armoury", "Weaponsmith", "Temple",
	"Alchemist", "Magic shop", "black market"
};

static cptr mule_order_name[3] = { "sell", "identify, then sell", "for you" };


/*** Pack ***/

static int mule_count(player_type *p_ptr)
{
	int i, n = 0;
	for (i = 0; i < MULE_PACK; i++) if (p_ptr->mule_inven[i].k_idx) n++;
	return n;
}

/* Close up the gaps */
static void mule_compact(player_type *p_ptr)
{
	int i, j = 0;
	for (i = 0; i < MULE_PACK; i++)
	{
		if (!p_ptr->mule_inven[i].k_idx) continue;
		if (i != j)
		{
			p_ptr->mule_inven[j] = p_ptr->mule_inven[i];
			p_ptr->mule_order[j] = p_ptr->mule_order[i];
			WIPE(&p_ptr->mule_inven[i], object_type);
			p_ptr->mule_order[i] = MULE_SELL;
		}
		j++;
	}
}

/* The slot an item would go in (stacking with the same item and order),
 * or -1 if the pack is full */
static int mule_slot_for(player_type *p_ptr, object_type *o_ptr, byte order)
{
	int i, empty = -1;
	for (i = 0; i < MULE_PACK; i++)
	{
		object_type *j_ptr = &p_ptr->mule_inven[i];
		if (!j_ptr->k_idx) { if (empty < 0) empty = i; continue; }
		if (p_ptr->mule_order[i] == order && object_similar(p_ptr, j_ptr, o_ptr)) return i;
	}
	return empty;
}

static bool mule_add(player_type *p_ptr, object_type *o_ptr, byte order)
{
	int i = mule_slot_for(p_ptr, o_ptr, order);
	if (i < 0) return FALSE;
	if (p_ptr->mule_inven[i].k_idx) object_absorb(p_ptr, &p_ptr->mule_inven[i], o_ptr);
	else
	{
		p_ptr->mule_inven[i] = *o_ptr;
		p_ptr->mule_order[i] = order;
	}
	return TRUE;
}

/* Has it anything to do in town? */
static bool mule_has_errands(player_type *p_ptr)
{
	int i;
	for (i = 0; i < MULE_PACK; i++)
		if (p_ptr->mule_inven[i].k_idx && p_ptr->mule_order[i] != MULE_KEEP) return TRUE;
	for (i = 0; i < MULE_WANTS; i++)
		if (p_ptr->mule_wants[i].name[0] && p_ptr->mule_wants[i].qty) return TRUE;
	return FALSE;
}

/* Lose everything it carries (it was killed) */
static void mule_lose_all(player_type *p_ptr)
{
	int i;
	for (i = 0; i < MULE_PACK; i++)
	{
		WIPE(&p_ptr->mule_inven[i], object_type);
		p_ptr->mule_order[i] = MULE_SELL;
	}
	p_ptr->mule_pouch = 0;
	p_ptr->mule_earned = 0;
}


/*** Ledger (what happened on the trip) ***/

static void mule_log(player_type *p_ptr, cptr text)
{
	int n = p_ptr->mule_ledger_n;
	if (n >= MULE_LEDGER)
	{
		/* Keep the latest */
		memmove(p_ptr->mule_ledger[0], p_ptr->mule_ledger[1], sizeof(p_ptr->mule_ledger[0]) * (MULE_LEDGER - 1));
		n = MULE_LEDGER - 1;
	}
	my_strcpy(p_ptr->mule_ledger[n], text, sizeof(p_ptr->mule_ledger[n]));
	p_ptr->mule_ledger_n = n + 1;
}

static void mule_where(player_type *p_ptr, char *buf, size_t len)
{
	switch (p_ptr->mule_state)
	{
		case MULE_WITH_YOU: my_strcpy(buf, "with you", len); break;
		case MULE_TO_TOWN: strnfmt(buf, len, "on the way to town (%ld s)", (long)p_ptr->mule_timer); break;
		case MULE_IN_TOWN: strnfmt(buf, len, "in town (%ld s)", (long)p_ptr->mule_timer); break;
		case MULE_COMING_BACK: strnfmt(buf, len, "on the way back (%ld s)", (long)p_ptr->mule_timer); break;
		default: my_strcpy(buf, "with you", len); break;
	}
}

/* "<lead> Buy one in town (Ctrl-L): basic 100, ..." */
static void mule_prices_msg(player_type *p_ptr, cptr lead)
{
	msg_format(p_ptr, "%s Buy one in town (Ctrl-L): 1) basic mule %ld gold, 2) smart mule %ld, 3) fast mule %ld, 4) assistant %ld.",
		lead, (long)cfg_mule_price[MULE_BASIC], (long)cfg_mule_price[MULE_SMART],
		(long)cfg_mule_price[MULE_FAST], (long)cfg_mule_price[MULE_ASSISTANT]);
}

/* Is it here to take orders? Says why not. */
static bool mule_here(player_type *p_ptr)
{
	char where[80];
	if (p_ptr->mule_kind == MULE_NONE)
	{
		mule_prices_msg(p_ptr, "You have no mule.");
		return FALSE;
	}
	if (p_ptr->mule_state == MULE_WITH_YOU) return TRUE;
	mule_where(p_ptr, where, sizeof(where));
	msg_format(p_ptr, "Your %s is %s.", mule_kind_name(p_ptr->mule_kind), where);
	return FALSE;
}


/*** Commands ***/

static void mule_give(player_type *p_ptr, int item, int amt, byte order)
{
	object_type *o_ptr, gift;
	char o_name[80];

	if (!mule_here(p_ptr)) return;
	if (order == MULE_IDENTIFY && !mule_can_identify(p_ptr->mule_kind))
	{
		msg_print(p_ptr, "Only a smart mule or an assistant can identify things.");
		return;
	}
	if (item < 0 || item >= INVEN_PACK || !p_ptr->inventory[item].k_idx)
	{
		msg_print(p_ptr, "You can only give your mule things from your pack.");
		return;
	}
	o_ptr = &p_ptr->inventory[item];
	if (true_artifact_p(o_ptr))
	{
		msg_print(p_ptr, "Your mule won't carry artifacts.");
		return;
	}
	if (amt <= 0 || amt > o_ptr->number) amt = o_ptr->number;

	gift = *o_ptr;
	gift.number = amt;
	if (mule_slot_for(p_ptr, &gift, order) < 0)
	{
		msg_print(p_ptr, "Your mule's pack is full.");
		return;
	}

	/* Share out wand/staff charges, then hand it over */
	distribute_charges(o_ptr, &gift, amt);
	mule_add(p_ptr, &gift, order);

	object_desc(p_ptr, o_name, sizeof(o_name), &gift, TRUE, 3);
	msg_format(p_ptr, "You give your mule %s (%s).", o_name, mule_order_name[order]);
	inven_item_increase(p_ptr, item, -amt);
	inven_item_describe(p_ptr, item);
	inven_item_optimize(p_ptr, item);
}

void do_cmd_mule_give(player_type *p_ptr, int item, int amt)
{
	mule_give(p_ptr, item, amt, MULE_SELL);
}

void do_cmd_mule_give_identify(player_type *p_ptr, int item, int amt)
{
	mule_give(p_ptr, item, amt, MULE_IDENTIFY);
}

/* Take everything back (as much as fits) */
void do_cmd_mule_take(player_type *p_ptr)
{
	int i, got = 0, left = 0;

	if (!mule_here(p_ptr)) return;
	for (i = 0; i < MULE_PACK; i++)
	{
		object_type *o_ptr = &p_ptr->mule_inven[i];
		if (!o_ptr->k_idx) continue;
		if (!inven_carry_okay(p_ptr, o_ptr)) { left++; continue; }
		inven_carry(p_ptr, o_ptr);
		WIPE(o_ptr, object_type);
		p_ptr->mule_order[i] = MULE_SELL;
		got++;
	}
	mule_compact(p_ptr);
	if (!got && !left) msg_print(p_ptr, "Your mule isn't carrying anything.");
	else if (!left) msg_format(p_ptr, "You take back %d item%s from your mule.", got, got == 1 ? "" : "s");
	else msg_format(p_ptr, "You take back %d item%s; %d won't fit in your pack.", got, got == 1 ? "" : "s", left);
}

/* Set off for town from where you are */
static void mule_start_trip(player_type *p_ptr)
{
	p_ptr->mule_ledger_n = 0;
	p_ptr->mule_earned = 0;
	p_ptr->mule_depth = p_ptr->dun_depth;
	p_ptr->mule_state = MULE_TO_TOWN;
	p_ptr->mule_timer = mule_travel_secs(p_ptr->dun_depth, cfg_mule_travel_base, cfg_mule_travel_level,
		cfg_mule_time_scale, mule_is_fast(p_ptr->mule_kind));
	if (p_ptr->mule_timer)
		msg_format(p_ptr, "Your %s sets off for town (about %ld seconds each way).",
			mule_kind_name(p_ptr->mule_kind), (long)p_ptr->mule_timer);
	else msg_format(p_ptr, "Your %s heads off into town.", mule_kind_name(p_ptr->mule_kind));
}

void do_cmd_mule_send(player_type *p_ptr)
{
	if (!mule_here(p_ptr)) return;
	if (!mule_has_errands(p_ptr))
	{
		msg_format(p_ptr, "Your %s has nothing to sell or buy.", mule_kind_name(p_ptr->mule_kind));
		return;
	}
	mule_start_trip(p_ptr);
}

/*
 * Buy a mule in town (1 basic, 2 smart, 3 fast, 4 assistant), or trade
 * up to a dearer one by paying the difference. Its pack, pouch, settings
 * and shopping list carry over.
 */
void do_cmd_mule_buy(player_type *p_ptr, int kind)
{
	int have = p_ptr->mule_kind;
	s32b cost = mule_trade_cost(have, kind, cfg_mule_price);

	if (kind < MULE_BASIC || kind > MULE_ASSISTANT)
	{
		mule_prices_msg(p_ptr, "Which mule?");
		return;
	}
	if (p_ptr->dun_depth != 0)
	{
		msg_print(p_ptr, "Mules are sold in town.");
		return;
	}
	if (have != MULE_NONE && p_ptr->mule_state != MULE_WITH_YOU)
	{
		msg_format(p_ptr, "Wait for your %s to come back first.", mule_kind_name(have));
		return;
	}
	if (cost < 0)
	{
		msg_format(p_ptr, "You have a %s; you can only trade up to a dearer one.", mule_kind_name(have));
		return;
	}
	if (p_ptr->au < cost)
	{
		msg_format(p_ptr, "A %s costs %ld gold%s.", mule_kind_name(kind), (long)cost,
			have != MULE_NONE ? " with your old one traded in" : "");
		return;
	}

	p_ptr->au -= cost;
	p_ptr->redraw |= (PR_GOLD);
	p_ptr->mule_kind = kind;
	p_ptr->mule_state = MULE_WITH_YOU;
	p_ptr->mule_timer = 0;
	if (!mule_can_loot(kind)) p_ptr->mule_autoloot = FALSE;
	if (have == MULE_NONE) msg_format(p_ptr, "You buy a %s for %ld gold.", mule_kind_name(kind), (long)cost);
	else msg_format(p_ptr, "You trade your %s in for a %s (%ld gold).", mule_kind_name(have), mule_kind_name(kind), (long)cost);
}

/* A heading on the status page */
static void mule_page_heading(cptr text)
{
	text_out("\n");
	text_out_c(TERM_YELLOW, text);
	text_out("\n");
}

/*
 * Mule status: a one-line summary in the messages, and the whole picture
 * on a page you can scroll (like the help screens): where it is, its
 * settings, what it carries, the shopping list and the last trip.
 */
void do_cmd_mule_status(player_type *p_ptr)
{
	char where[80], o_name[80], line[200];
	int i, n = 0;

	if (p_ptr->mule_kind == MULE_NONE)
	{
		mule_prices_msg(p_ptr, "You have no mule.");
		return;
	}

	mule_where(p_ptr, where, sizeof(where));
	msg_format(p_ptr, "Your %s is %s. Pouch: %ld gold. Floor price: %ld gold.",
		mule_kind_name(p_ptr->mule_kind), where, (long)p_ptr->mule_pouch,
		(long)mule_floor_of(p_ptr->mule_floor));

	text_out_init(p_ptr);

	strnfmt(line, sizeof(line), "Your %s is %s.\n", mule_kind_name(p_ptr->mule_kind), where);
	text_out(line);
	strnfmt(line, sizeof(line), "Pouch: %ld gold.  Floor price: %ld gold (it won't sell anything for less).\n",
		(long)p_ptr->mule_pouch, (long)mule_floor_of(p_ptr->mule_floor));
	text_out(line);
	if (mule_can_loot(p_ptr->mule_kind))
		text_out(p_ptr->mule_autoloot ? "Auto-loot: on.\n" : "Auto-loot: off.\n");

	strnfmt(line, sizeof(line), "Pack (%d of %d)", mule_count(p_ptr), MULE_PACK);
	mule_page_heading(line);
	for (i = 0; i < MULE_PACK; i++)
	{
		if (!p_ptr->mule_inven[i].k_idx) continue;
		object_desc(p_ptr, o_name, sizeof(o_name), &p_ptr->mule_inven[i], TRUE, 3);
		strnfmt(line, sizeof(line), "  %s (%s)\n", o_name, mule_order_name[p_ptr->mule_order[i]]);
		text_out(line);
	}
	if (!mule_count(p_ptr)) text_out("  Empty.\n");

	mule_page_heading("Shopping list (black market)");
	for (i = 0; i < MULE_WANTS; i++)
	{
		mule_want *w = &p_ptr->mule_wants[i];
		if (!w->name[0]) continue;
		strnfmt(line, sizeof(line), "  %d) \"%s\", up to %ld gold\n", i + 1, w->name, (long)w->max_price);
		text_out(line);
		n++;
	}
	if (!n) text_out("  Nothing.\n");

	mule_page_heading("Last trip");
	for (i = 0; i < p_ptr->mule_ledger_n; i++)
	{
		strnfmt(line, sizeof(line), "  %s\n", p_ptr->mule_ledger[i]);
		text_out(line);
	}
	if (!p_ptr->mule_ledger_n) text_out("  No trips yet.\n");

	text_out_done();
	send_term_header(p_ptr, NTERM_BROWSE | NTERM_CLEAR, "Pack mule");
	send_prepared_info(p_ptr, NTERM_WIN_SPECIAL, STREAM_SPECIAL_TEXT, NTERM_BROWSE | NTERM_ICKY);
}

void do_cmd_mule_pouch_give(player_type *p_ptr, int amt)
{
	if (!mule_here(p_ptr)) return;
	if (amt <= 0) return;
	if (amt > p_ptr->au)
	{
		msg_print(p_ptr, "You don't have that much gold.");
		return;
	}
	p_ptr->au -= amt;
	p_ptr->mule_pouch += amt;
	p_ptr->redraw |= (PR_GOLD);
	msg_format(p_ptr, "You put %ld gold in your mule's pouch (%ld in all).", (long)amt, (long)p_ptr->mule_pouch);
}

void do_cmd_mule_pouch_take(player_type *p_ptr, int amt)
{
	if (!mule_here(p_ptr)) return;
	if (amt <= 0) return;
	if (!p_ptr->mule_pouch)
	{
		msg_print(p_ptr, "Your mule's pouch is empty. It only holds gold you put in for fees and shopping; sales are paid to you when it returns.");
		return;
	}
	if (amt > p_ptr->mule_pouch) amt = p_ptr->mule_pouch;
	p_ptr->mule_pouch -= amt;
	p_ptr->au += amt;
	p_ptr->redraw |= (PR_GOLD);
	msg_format(p_ptr, "You take %ld gold from your mule's pouch (%ld left).", (long)amt, (long)p_ptr->mule_pouch);
}

void do_cmd_mule_floor(player_type *p_ptr, int value)
{
	if (value <= 0) return;
	p_ptr->mule_floor = value;
	msg_format(p_ptr, "Your mule won't sell anything for less than %ld gold.", (long)value);
}

/* Add to the shopping list: items whose name contains 'name', up to
 * 'price' gold each */
void do_cmd_mule_want(player_type *p_ptr, int price, char *name)
{
	int i;
	char buf[40];

	my_strcpy(buf, name ? name : "", sizeof(buf));
	while (buf[0] == ' ') memmove(buf, buf + 1, strlen(buf));
	if (!buf[0] || price <= 0) return;

	for (i = 0; i < MULE_WANTS; i++) if (!p_ptr->mule_wants[i].name[0]) break;
	if (i == MULE_WANTS)
	{
		msg_format(p_ptr, "Your shopping list is full (%d). Remove an entry first.", MULE_WANTS);
		return;
	}
	my_strcpy(p_ptr->mule_wants[i].name, buf, sizeof(p_ptr->mule_wants[i].name));
	p_ptr->mule_wants[i].max_price = price;
	p_ptr->mule_wants[i].qty = 1;
	msg_format(p_ptr, "Shopping list %d: \"%s\", up to %ld gold. Put gold in the pouch to pay for it.",
		i + 1, buf, (long)price);
}

/* Remove entry 'which' (1-8) from the shopping list, or all (99) */
void do_cmd_mule_unwant(player_type *p_ptr, int which)
{
	int i;
	if (which == 99)
	{
		for (i = 0; i < MULE_WANTS; i++) WIPE(&p_ptr->mule_wants[i], mule_want);
		msg_print(p_ptr, "Your shopping list is empty.");
		return;
	}
	if (which < 1 || which > MULE_WANTS || !p_ptr->mule_wants[which - 1].name[0])
	{
		msg_print(p_ptr, "There's no such entry on your shopping list.");
		return;
	}
	WIPE(&p_ptr->mule_wants[which - 1], mule_want);
	msg_format(p_ptr, "Removed entry %d from your shopping list.", which);
}

void do_cmd_mule_autoloot(player_type *p_ptr)
{
	if (p_ptr->mule_kind != MULE_NONE && !mule_can_loot(p_ptr->mule_kind))
	{
		msg_format(p_ptr, "Only an assistant picks things up (trade up in town for %ld gold more).",
			(long)mule_trade_cost(p_ptr->mule_kind, MULE_ASSISTANT, cfg_mule_price));
		return;
	}
	if (!mule_here(p_ptr)) return;
	p_ptr->mule_autoloot = !p_ptr->mule_autoloot;
	if (p_ptr->mule_autoloot)
		msg_print(p_ptr, "Auto-loot on: your assistant picks up weapons, armour and unknown items you walk over.");
	else
		msg_print(p_ptr, "Auto-loot off.");
}


/*** Auto-loot ***/

/* Take the floor item o_ptr into the mule's pack, if it wants it.
 * The caller removes it from the floor. */
bool mule_autoloot(player_type *p_ptr, object_type *o_ptr)
{
	char o_name[80];

	if (!mule_can_loot(p_ptr->mule_kind)) return FALSE;
	if (!p_ptr->mule_autoloot || p_ptr->mule_state != MULE_WITH_YOU) return FALSE;
	if (!mule_loot_wanted(o_ptr->tval, object_aware_p(p_ptr, o_ptr) ? TRUE : FALSE)) return FALSE;
	if (true_artifact_p(o_ptr)) return FALSE;
	if (!obj_own_p(p_ptr, o_ptr) || protected_p(p_ptr, o_ptr, 'g')) return FALSE;
	if (mule_slot_for(p_ptr, o_ptr, MULE_IDENTIFY) < 0) return FALSE;

	object_own(p_ptr, o_ptr);
	object_desc(p_ptr, o_name, sizeof(o_name), o_ptr, TRUE, 3);
	mule_add(p_ptr, o_ptr, MULE_IDENTIFY);
	msg_format(p_ptr, "Your assistant picks up %s.", o_name);

	/* Nearly full: off to town by itself (identify, sell, bring back the
	 * good stuff) */
	if (mule_heads_off(p_ptr->mule_kind, mule_count(p_ptr)))
	{
		msg_print(p_ptr, "Your assistant's pack is nearly full.");
		mule_start_trip(p_ptr);
	}
	return TRUE;
}


/*** The trip ***/

/* A leg from (or to) depth 'depth': maybe an ambush. TRUE if killed. */
static bool mule_ambush(player_type *p_ptr, int depth)
{
	char o_name[80], buf[160];
	int chance = mule_ambush_pct(depth, cfg_mule_ambush, cfg_mule_ambush_max);
	int what = mule_ambush_result(randint0(100), chance, randint0(100), cfg_mule_death,
		mule_count(p_ptr) > 0);

	if (what == MULE_SAFE) return FALSE;

	if (what == MULE_KILLED)
	{
		char buf2[160];
		strnfmt(buf2, sizeof(buf2), "Your %s was killed in an ambush on the road! Everything it carried is lost.",
			mule_kind_name(p_ptr->mule_kind));
		mule_lose_all(p_ptr);
		p_ptr->mule_kind = MULE_NONE;
		p_ptr->mule_state = MULE_WITH_YOU;
		p_ptr->mule_timer = 0;
		p_ptr->mule_autoloot = FALSE;
		mule_log(p_ptr, buf2);
		msg_print(p_ptr, buf2);
		mule_prices_msg(p_ptr, "");
		return TRUE;
	}

	if (what == MULE_LOSE_ITEM)
	{
		/* After compacting, the used slots are 0..count-1 */
		int i;
		mule_compact(p_ptr);
		i = randint0(mule_count(p_ptr));
		{
			object_type one = p_ptr->mule_inven[i];
			one.number = 1;
			object_desc(p_ptr, o_name, sizeof(o_name), &one, TRUE, 3);
		}
		if (p_ptr->mule_inven[i].number > 1) p_ptr->mule_inven[i].number--;
		else WIPE(&p_ptr->mule_inven[i], object_type);
		mule_compact(p_ptr);
		strnfmt(buf, sizeof(buf), "Ambushed on the road: lost %s.", o_name);
	}
	else
	{
		s32b lost = (p_ptr->mule_earned + p_ptr->mule_pouch) / 4;
		s32b from_earned = MIN(lost, p_ptr->mule_earned);
		p_ptr->mule_earned -= from_earned;
		p_ptr->mule_pouch -= (lost - from_earned);
		if (!lost) strnfmt(buf, sizeof(buf), "Ambushed on the road, but it had nothing worth taking.");
		else strnfmt(buf, sizeof(buf), "Ambushed on the road: lost %ld gold.", (long)lost);
	}
	mule_log(p_ptr, buf);
	msg_format(p_ptr, "Your mule: %s", buf);
	return FALSE;
}

/* In town: identify what it should (paying from the pouch), then sell
 * each item to the best-paying store, never under the floor */
static void mule_sell_all(player_type *p_ptr)
{
	char o_name[80], buf[160];
	s32b fee = -1, floor = mule_floor_of(p_ptr->mule_floor);
	int i, st;

	for (i = 0; i < MULE_PACK; i++)
	{
		object_type *o_ptr = &p_ptr->mule_inven[i];
		s32b offers[7];
		int best;

		if (!o_ptr->k_idx || p_ptr->mule_order[i] == MULE_KEEP) continue;

		if (p_ptr->mule_order[i] == MULE_IDENTIFY && mule_can_identify(p_ptr->mule_kind))
		{
			if (!object_aware_p(p_ptr, o_ptr) || !object_known_p(p_ptr, o_ptr))
			{
				if (fee < 0) fee = store_identify_fee(p_ptr);
				object_desc(p_ptr, o_name, sizeof(o_name), o_ptr, TRUE, 3);
				if (p_ptr->mule_pouch >= fee)
				{
					p_ptr->mule_pouch -= fee;
					object_aware(p_ptr, o_ptr);
					object_known(o_ptr);
					object_desc(p_ptr, o_name, sizeof(o_name), o_ptr, TRUE, 3);
					strnfmt(buf, sizeof(buf), "Identified %s (%ld gold).", o_name, (long)fee);
				}
				else strnfmt(buf, sizeof(buf), "Not enough in the pouch to identify %s (%ld gold); sold as it is.", o_name, (long)fee);
				mule_log(p_ptr, buf);
			}

			/* Magic items (special or artifact) come back to you */
			if (object_known_p(p_ptr, o_ptr) && (o_ptr->name1 || o_ptr->name2))
			{
				object_desc(p_ptr, o_name, sizeof(o_name), o_ptr, TRUE, 3);
				strnfmt(buf, sizeof(buf), "Bringing back %s: too good to sell.", o_name);
				mule_log(p_ptr, buf);
				p_ptr->mule_order[i] = MULE_KEEP;
				continue;
			}
		}

		for (st = 0; st < 7; st++) offers[st] = store_mule_offer(p_ptr, st, o_ptr);
		best = mule_best_offer(offers, 7);
		object_desc(p_ptr, o_name, sizeof(o_name), o_ptr, TRUE, 3);

		if (best < 0)
		{
			strnfmt(buf, sizeof(buf), "No store would buy %s; bringing it back.", o_name);
			p_ptr->mule_order[i] = MULE_KEEP;
		}
		else if (!mule_offer_ok(offers[best], floor))
		{
			strnfmt(buf, sizeof(buf), "Brought back %s: the best offer was %ld gold (%s), under your %ld-gold floor price.",
				o_name, (long)offers[best], mule_store_name[best], (long)floor);
			p_ptr->mule_order[i] = MULE_KEEP;
		}
		else
		{
			/* Sold: the store and you learn what it was (as in person) */
			p_ptr->mule_earned += offers[best];
			object_aware(p_ptr, o_ptr);
			object_known(o_ptr);
			object_desc(p_ptr, o_name, sizeof(o_name), o_ptr, TRUE, 3);
			strnfmt(buf, sizeof(buf), "Sold %s to the %s for %ld gold.", o_name, mule_store_name[best], (long)offers[best]);
			store_mule_sold(p_ptr, best, o_ptr);
			WIPE(o_ptr, object_type);
			p_ptr->mule_order[i] = MULE_SELL;
		}
		mule_log(p_ptr, buf);
	}
	mule_compact(p_ptr);
}

/* In town: buy what's on the shopping list from the black market, from
 * the pouch (checked every second while it's in town) */
static void mule_shop(player_type *p_ptr)
{
	char o_name[80], buf[160];
	int w, i;
	bool again = TRUE;

	while (again)
	{
		again = FALSE;
		for (w = 0; w < MULE_WANTS && !again; w++)
		{
			mule_want *want = &p_ptr->mule_wants[w];
			if (!want->name[0] || !want->qty) continue;

			for (i = 0; i < store_bm_count(); i++)
			{
				object_type o, bought;
				s32b price;
				int amt;

				if (!store_bm_peek(p_ptr, i, &o, &price)) continue;
				object_desc(p_ptr, o_name, sizeof(o_name), &o, TRUE, 3);
				if (!mule_want_matches(want, o_name, price)) continue;

				amt = MIN(want->qty, o.number);
				if (price > 0) amt = MIN(amt, p_ptr->mule_pouch / price);
				if (amt <= 0) continue;
				o.number = amt;
				if (mule_slot_for(p_ptr, &o, MULE_KEEP) < 0) continue;

				store_bm_take(i, amt, &bought);
				p_ptr->mule_pouch -= price * amt;
				mule_add(p_ptr, &bought, MULE_KEEP);
				object_desc(p_ptr, o_name, sizeof(o_name), &bought, TRUE, 3);
				strnfmt(buf, sizeof(buf), "Bought %s from the black market for %ld gold.", o_name, (long)(price * amt));
				mule_log(p_ptr, buf);

				want->qty -= amt;
				if (!want->qty) WIPE(want, mule_want);

				/* The stock changed: look again */
				again = TRUE;
				break;
			}
		}
	}
}

/* Back with you: hand over the gold and what it brought back */
static void mule_arrive(player_type *p_ptr)
{
	int i, given = 0, left = 0, sold = 0;
	s32b gold = p_ptr->mule_earned;

	p_ptr->mule_state = MULE_WITH_YOU;
	p_ptr->mule_timer = 0;
	p_ptr->mule_earned = 0;
	p_ptr->au += gold;
	p_ptr->redraw |= (PR_GOLD);

	for (i = 0; i < MULE_PACK; i++)
	{
		object_type *o_ptr = &p_ptr->mule_inven[i];
		if (!o_ptr->k_idx || p_ptr->mule_order[i] != MULE_KEEP) continue;
		if (!inven_carry_okay(p_ptr, o_ptr)) { left++; continue; }
		inven_carry(p_ptr, o_ptr);
		WIPE(o_ptr, object_type);
		p_ptr->mule_order[i] = MULE_SELL;
		given++;
	}
	mule_compact(p_ptr);

	/* How many lots it sold (from the trip's report) */
	for (i = 0; i < p_ptr->mule_ledger_n; i++)
		if (!strncmp(p_ptr->mule_ledger[i], "Sold ", 5)) sold++;

	msg_format(p_ptr, "Your %s is back with %ld gold (sold %d)%s; you now have %ld gold.",
		mule_kind_name(p_ptr->mule_kind), (long)gold, sold,
		given ? format(" and %d item%s for you", given, given == 1 ? "" : "s") : "",
		(long)p_ptr->au);
	if (left) msg_format(p_ptr, "%d item%s stay in its pack (yours is full).", left, left == 1 ? "" : "s");
	if (p_ptr->mule_ledger_n) msg_print(p_ptr, "Mule status (W) has the full report.");
}

/*
 * Once a second, for each player in the game: move the trip along.
 * Zero-length legs (in town, or a time scale of 0) pass at once.
 */
void mule_second(player_type *p_ptr)
{
	int steps;

	if (p_ptr->mule_kind == MULE_NONE || p_ptr->mule_state == MULE_WITH_YOU) return;

	/* Shop every second while in town */
	if (p_ptr->mule_state == MULE_IN_TOWN) mule_shop(p_ptr);

	if (p_ptr->mule_timer > 0) p_ptr->mule_timer--;

	for (steps = 0; steps < 4 && p_ptr->mule_timer <= 0; steps++)
	{
		switch (p_ptr->mule_state)
		{
			case MULE_TO_TOWN:
				if (mule_ambush(p_ptr, p_ptr->mule_depth)) return;
				p_ptr->mule_state = MULE_IN_TOWN;
				p_ptr->mule_timer = mule_town_secs(cfg_mule_town_time, cfg_mule_time_scale);
				mule_sell_all(p_ptr);
				mule_shop(p_ptr);
				break;

			case MULE_IN_TOWN:
				p_ptr->mule_state = MULE_COMING_BACK;
				p_ptr->mule_depth = p_ptr->dun_depth;
				p_ptr->mule_timer = mule_travel_secs(p_ptr->dun_depth, cfg_mule_travel_base,
					cfg_mule_travel_level, cfg_mule_time_scale, mule_is_fast(p_ptr->mule_kind));
				break;

			case MULE_COMING_BACK:
				/* Wait while you're changing level */
				if (p_ptr->new_level_flag) return;
				if (mule_ambush(p_ptr, p_ptr->mule_depth)) return;
				mule_arrive(p_ptr);
				return;

			default:
				return;
		}
	}
}
