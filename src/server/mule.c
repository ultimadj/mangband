/* File: mule.c */
/* Purpose: the pack mule.
 *
 * Buy a mule in town (Ctrl-L): a basic mule sells, a smart mule also
 * identifies, a fast mule travels in half the time, an assistant is smart
 * and fast and collects loot, and an arcane assistant is an assistant that
 * travels by Word of Recall. Trade up by paying the difference. Give it
 * items from your pack (to sell, or to identify and then sell), gold for
 * its pouch, a black market shopping list and supplies to keep (Identify
 * scrolls, ammo, food), then send it to town. It travels from your depth,
 * spends some time in town, and comes back to wherever you are:
 *   - in town it identifies what it should (its own Identify scrolls
 *     first, else the Alchemist's price from its takings and pouch), sells
 *     each item to the store that pays most (never under your floor
 *     price), restocks its supplies, buys what's on your list from the
 *     black market (only while there), and on leaving tops the pouch up to
 *     your pouch target from the takings;
 *   - on each leg it can be ambushed, more often the deeper you are: it
 *     loses an item or some gold, or is killed with everything it carries
 *     (an arcane assistant going by Recall is never ambushed);
 *   - back with you it hands over the rest of the gold and the items it
 *     brought back (bought, too good to sell, or not worth your floor price).
 * An assistant with auto-loot on, while it's with you, picks up weapons,
 * armour and unknown potions/scrolls/devices/jewellery that you walk over
 * or have seen on the level (one every 3 seconds). When its pack is full
 * (or you send it) it first swaps its cheapest things for better ones it
 * has seen, then identifies its equipment with its Identify scrolls, hands
 * you anything as good as what you wear, and sets off.
 *
 * Trip times count only while you're in the game. The rules (times, odds,
 * best offer, floor, loot filter, budgets) are in mule-rules.h.
 */

#include "mangband.h"
#include "mule-rules.h"

/* The stores, as the mule names them (store_mule_offer's 0-6) */
static cptr mule_store_name[7] =
{
	"General Store", "Armoury", "Weaponsmith", "Temple",
	"Alchemist", "Magic shop", "black market"
};

static cptr mule_order_name[4] = { "sell", "identify, then sell", "for you", "supplies" };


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

/*** Supplies (Identify scrolls, ammo, food) ***/

static cptr mule_keep_name[MULE_KEEPS] = { "Identify scrolls", "ammo", "rations" };

/* The store that sells each supply (store_mule_offer's 0-6) */
static int mule_keep_store[MULE_KEEPS] = { 4, 0, 0 };

/* What supply 'which' is: FALSE if there's nothing to buy (no launcher) */
static bool mule_keep_kind(player_type *p_ptr, int which, int *tval, int *sval)
{
	switch (which)
	{
		case MULE_KEEP_IDENTIFY: *tval = TV_SCROLL; *sval = SV_SCROLL_IDENTIFY; return TRUE;
		case MULE_KEEP_AMMO:
			if (!p_ptr->inventory[INVEN_BOW].k_idx || !p_ptr->tval_ammo) return FALSE;
			*tval = p_ptr->tval_ammo; *sval = SV_AMMO_NORMAL; return TRUE;
		case MULE_KEEP_FOOD: *tval = TV_FOOD; *sval = SV_FOOD_RATION; return TRUE;
	}
	return FALSE;
}

/* Is slot i one of its supplies of kind 'which'? */
static bool mule_is_supply(player_type *p_ptr, int i, int which)
{
	object_type *o_ptr = &p_ptr->mule_inven[i];
	if (!o_ptr->k_idx || p_ptr->mule_order[i] != MULE_STOCK) return FALSE;
	switch (which)
	{
		case MULE_KEEP_IDENTIFY: return (o_ptr->tval == TV_SCROLL && o_ptr->sval == SV_SCROLL_IDENTIFY);
		case MULE_KEEP_AMMO: return (o_ptr->tval == TV_SHOT || o_ptr->tval == TV_ARROW || o_ptr->tval == TV_BOLT);
		case MULE_KEEP_FOOD: return (o_ptr->tval == TV_FOOD);
	}
	return FALSE;
}

/* How many of supply 'which' it has */
static int mule_supply_count(player_type *p_ptr, int which)
{
	int i, n = 0;
	for (i = 0; i < MULE_PACK; i++)
		if (mule_is_supply(p_ptr, i, which)) n += p_ptr->mule_inven[i].number;
	return n;
}

/* How many it should buy to restock supply 'which' */
static int mule_supply_need(player_type *p_ptr, int which)
{
	int tval, sval;
	if (!p_ptr->mule_keep[which] || !mule_keep_kind(p_ptr, which, &tval, &sval)) return 0;
	return mule_stock_need(p_ptr->mule_keep[which], mule_supply_count(p_ptr, which));
}

/* Read one of its Identify scrolls on o_ptr. FALSE if it has none. */
static bool mule_read_identify(player_type *p_ptr, object_type *o_ptr)
{
	int i;
	for (i = 0; i < MULE_PACK; i++)
	{
		if (!mule_is_supply(p_ptr, i, MULE_KEEP_IDENTIFY)) continue;
		if (p_ptr->mule_inven[i].number > 1) p_ptr->mule_inven[i].number--;
		else
		{
			WIPE(&p_ptr->mule_inven[i], object_type);
			p_ptr->mule_order[i] = MULE_SELL;
		}
		object_aware(p_ptr, o_ptr);
		object_known(o_ptr);
		return TRUE;
	}
	return FALSE;
}

/* Has it anything to do in town? */
static bool mule_has_errands(player_type *p_ptr)
{
	int i;
	for (i = 0; i < MULE_PACK; i++)
		if (p_ptr->mule_inven[i].k_idx && p_ptr->mule_order[i] != MULE_KEEP && p_ptr->mule_order[i] != MULE_STOCK) return TRUE;
	for (i = 0; i < MULE_WANTS; i++)
		if (p_ptr->mule_wants[i].name[0] && p_ptr->mule_wants[i].qty) return TRUE;
	for (i = 0; i < MULE_KEEPS; i++)
		if (mule_supply_need(p_ptr, i)) return TRUE;
	return FALSE;
}


/*** Great items (as good as what you wear) ***/

/* Worth of one of o_ptr, as the game prices it with what you know */
static s32b mule_value_one(player_type *p_ptr, object_type *o_ptr)
{
	object_type one = *o_ptr;
	one.number = 1;
	return object_value(p_ptr, &one);
}

/* Is a known item at least as good as what you wear in its slot (or the
 * slot is empty)? Artifacts always are. Only things you wear count. */
static bool mule_great(player_type *p_ptr, object_type *o_ptr)
{
	int slot;
	s32b value, worn;
	bool wearing;

	if (!object_known_p(p_ptr, o_ptr)) return FALSE;
	slot = wield_slot(p_ptr, o_ptr);	/* -1 for things you don't wear */
	if (slot < INVEN_WIELD || slot >= INVEN_TOTAL) return FALSE;
	if (o_ptr->name1) return TRUE;

	value = mule_value_one(p_ptr, o_ptr);
	if (value <= 0) return FALSE;	/* Cursed or broken */

	wearing = p_ptr->inventory[slot].k_idx ? TRUE : FALSE;
	worn = wearing ? mule_value_one(p_ptr, &p_ptr->inventory[slot]) : 0;

	/* Two ring slots: beat the weaker ring */
	if (o_ptr->tval == TV_RING && p_ptr->inventory[INVEN_LEFT].k_idx && p_ptr->inventory[INVEN_RIGHT].k_idx)
		worn = MIN(mule_value_one(p_ptr, &p_ptr->inventory[INVEN_LEFT]),
			mule_value_one(p_ptr, &p_ptr->inventory[INVEN_RIGHT]));

	return mule_is_upgrade(value, worn, wearing);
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
	msg_format(p_ptr, "%s Buy one in town (Ctrl-L): 1) basic mule %ld gold, 2) smart mule %ld, 3) fast mule %ld, 4) assistant %ld, 5) arcane assistant %ld.",
		lead, (long)cfg_mule_price[MULE_BASIC], (long)cfg_mule_price[MULE_SMART],
		(long)cfg_mule_price[MULE_FAST], (long)cfg_mule_price[MULE_ASSISTANT],
		(long)cfg_mule_price[MULE_ARCANE]);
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

/* Is slot i a supply it should keep (one you've asked it to stock)? */
static bool mule_keeps_slot(player_type *p_ptr, int i)
{
	int which;
	for (which = 0; which < MULE_KEEPS; which++)
		if (p_ptr->mule_keep[which] && mule_is_supply(p_ptr, i, which)) return TRUE;
	return FALSE;
}

/* Take its ammo and food (the supplies you've paid for through its pouch) */
void do_cmd_mule_take_supplies(player_type *p_ptr)
{
	int i, got = 0, left = 0;
	char o_name[80];

	if (!mule_here(p_ptr)) return;
	for (i = 0; i < MULE_PACK; i++)
	{
		object_type *o_ptr = &p_ptr->mule_inven[i];
		if (!mule_is_supply(p_ptr, i, MULE_KEEP_AMMO) && !mule_is_supply(p_ptr, i, MULE_KEEP_FOOD)) continue;
		if (!inven_carry_okay(p_ptr, o_ptr)) { left++; continue; }
		object_desc(p_ptr, o_name, sizeof(o_name), o_ptr, TRUE, 3);
		msg_format(p_ptr, "You take %s from your mule.", o_name);
		inven_carry(p_ptr, o_ptr);
		WIPE(o_ptr, object_type);
		p_ptr->mule_order[i] = MULE_SELL;
		got++;
	}
	mule_compact(p_ptr);
	if (!got && !left) msg_print(p_ptr, "Your mule has no ammo or food. Set how much to keep (Ctrl-K, Ctrl-N) and it restocks in town.");
	else if (left) msg_format(p_ptr, "%d won't fit in your pack.", left);
}

/* Take everything back (as much as fits), except the supplies it keeps */
void do_cmd_mule_take(player_type *p_ptr)
{
	int i, got = 0, left = 0;

	if (!mule_here(p_ptr)) return;
	for (i = 0; i < MULE_PACK; i++)
	{
		object_type *o_ptr = &p_ptr->mule_inven[i];
		if (!o_ptr->k_idx) continue;
		if (mule_keeps_slot(p_ptr, i)) continue;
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

/*** Collecting loot you've seen (assistants) ***/

/* Would it pick up floor item o_idx? (Seen by you, on your level, lying
 * on the floor, the kind it loots, and nobody's: not something a player
 * put down.) */
static bool mule_seen_wanted(player_type *p_ptr, int o_idx)
{
	object_type *o_ptr = &o_list[o_idx];
	if (!o_ptr->k_idx || o_ptr->held_m_idx) return FALSE;
	if (o_ptr->dun_depth != p_ptr->dun_depth) return FALSE;
	if (!p_ptr->obj_vis[o_idx]) return FALSE;
	if (o_ptr->owner_id) return FALSE;
	if (true_artifact_p(o_ptr)) return FALSE;
	return mule_loot_wanted(o_ptr->tval, object_aware_p(p_ptr, o_ptr) ? TRUE : FALSE);
}

/* The most valuable item it would pick up (0 if none), and its worth */
static int mule_best_seen(player_type *p_ptr, s32b *value)
{
	int i, best = 0;
	*value = -1;
	for (i = 1; i < o_max; i++)
	{
		s32b v;
		if (!mule_seen_wanted(p_ptr, i)) continue;
		v = object_value(p_ptr, &o_list[i]) * o_list[i].number;
		if (!best || v > *value) { best = i; *value = v; }
	}
	return best;
}

/* The cheapest thing it could drop for something better (not your items
 * or its supplies): its slot (-1 if none), and its worth */
static int mule_cheapest(player_type *p_ptr, s32b *value)
{
	int i, cheap = -1;
	*value = 0;
	for (i = 0; i < MULE_PACK; i++)
	{
		s32b v;
		if (!p_ptr->mule_inven[i].k_idx) continue;
		if (p_ptr->mule_order[i] != MULE_SELL && p_ptr->mule_order[i] != MULE_IDENTIFY) continue;
		v = object_value(p_ptr, &p_ptr->mule_inven[i]) * p_ptr->mule_inven[i].number;
		if (cheap < 0 || v < *value) { cheap = i; *value = v; }
	}
	return cheap;
}

/* Is there something on the level worth collecting (room for it, or
 * worth more than the cheapest thing it carries)? Its index, or 0. */
static int mule_worth_collecting(player_type *p_ptr, int *drop)
{
	s32b value, cheap_value;
	int o_idx = mule_best_seen(p_ptr, &value);

	*drop = -1;
	if (!o_idx) return 0;
	if (mule_slot_for(p_ptr, &o_list[o_idx], MULE_IDENTIFY) >= 0) return o_idx;
	*drop = mule_cheapest(p_ptr, &cheap_value);
	if (*drop >= 0 && mule_worth_swap(value, cheap_value)) return o_idx;
	*drop = -1;
	return 0;
}

/* Pick up one item you've seen (dropping its cheapest thing for it if
 * the pack is full). FALSE if there was nothing worth it. */
static bool mule_collect_one(player_type *p_ptr)
{
	object_type taken, dropped;
	char o_name[80], d_name[80];
	int drop, y, x, depth;
	int o_idx = mule_worth_collecting(p_ptr, &drop);

	if (!o_idx) return FALSE;

	/* Off the floor */
	taken = o_list[o_idx];
	y = taken.iy; x = taken.ix; depth = taken.dun_depth;
	delete_object_idx(o_idx);
	object_own(p_ptr, &taken);
	object_desc(p_ptr, o_name, sizeof(o_name), &taken, TRUE, 3);

	/* Full: leave its cheapest thing where the new one was (yours now, so
	 * it won't pick it up again) */
	if (drop >= 0)
	{
		dropped = p_ptr->mule_inven[drop];
		WIPE(&p_ptr->mule_inven[drop], object_type);
		p_ptr->mule_order[drop] = MULE_SELL;
		mule_compact(p_ptr);
		object_own(p_ptr, &dropped);
		object_desc(p_ptr, d_name, sizeof(d_name), &dropped, TRUE, 3);
		drop_near(&dropped, 0, depth, y, x);
		msg_format(p_ptr, "Your %s drops %s and picks up %s.", mule_kind_name(p_ptr->mule_kind), d_name, o_name);
	}
	else msg_format(p_ptr, "Your %s picks up %s.", mule_kind_name(p_ptr->mule_kind), o_name);

	mule_add(p_ptr, &taken, MULE_IDENTIFY);
	return TRUE;
}


/*** Setting off ***/

/*
 * Before leaving you: read its Identify scrolls on the equipment it
 * carries, and hand you anything as good as what you wear (you can give
 * it back to sell). Mules that can't identify skip this.
 */
static void mule_sort_loot(player_type *p_ptr)
{
	char o_name[80];
	int i;

	if (!mule_can_identify(p_ptr->mule_kind)) return;

	for (i = 0; i < MULE_PACK; i++)
	{
		object_type *o_ptr = &p_ptr->mule_inven[i];
		if (!o_ptr->k_idx || p_ptr->mule_order[i] != MULE_IDENTIFY) continue;
		if (wield_slot(p_ptr, o_ptr) < INVEN_WIELD) continue;
		if (object_known_p(p_ptr, o_ptr) && object_aware_p(p_ptr, o_ptr)) continue;
		if (!mule_read_identify(p_ptr, o_ptr)) break;
		object_desc(p_ptr, o_name, sizeof(o_name), o_ptr, TRUE, 3);
		msg_format(p_ptr, "Your %s reads Identify: %s.", mule_kind_name(p_ptr->mule_kind), o_name);
	}

	for (i = 0; i < MULE_PACK; i++)
	{
		object_type *o_ptr = &p_ptr->mule_inven[i];
		if (!o_ptr->k_idx || p_ptr->mule_order[i] != MULE_IDENTIFY) continue;
		if (!mule_great(p_ptr, o_ptr)) continue;
		object_desc(p_ptr, o_name, sizeof(o_name), o_ptr, TRUE, 3);
		if (!inven_carry_okay(p_ptr, o_ptr))
		{
			msg_format(p_ptr, "Your %s keeps %s for you (your pack is full).", mule_kind_name(p_ptr->mule_kind), o_name);
			p_ptr->mule_order[i] = MULE_KEEP;
			continue;
		}
		msg_format(p_ptr, "Your %s hands you %s: as good as what you wear. Give it back (O) to sell it.",
			mule_kind_name(p_ptr->mule_kind), o_name);
		inven_carry(p_ptr, o_ptr);
		WIPE(o_ptr, object_type);
		p_ptr->mule_order[i] = MULE_SELL;
	}
	mule_compact(p_ptr);
}

/* Set off for town from where you are */
static void mule_start_trip(player_type *p_ptr)
{
	char buf[160];
	s32b scroll = -1;

	mule_sort_loot(p_ptr);
	if (!mule_has_errands(p_ptr))
	{
		p_ptr->mule_leaving = FALSE;
		msg_format(p_ptr, "Your %s has nothing left to sell or buy.", mule_kind_name(p_ptr->mule_kind));
		return;
	}

	p_ptr->mule_ledger_n = 0;
	p_ptr->mule_earned = 0;
	p_ptr->mule_leaving = FALSE;
	p_ptr->mule_loot_wait = 0;
	p_ptr->mule_depth = p_ptr->dun_depth;
	p_ptr->mule_state = MULE_TO_TOWN;

	/* An arcane assistant reads Word of Recall, if the pouch pays for two */
	if (mule_by_recall(p_ptr->mule_kind) && p_ptr->dun_depth)
		scroll = store_mule_price(p_ptr, 4, TV_SCROLL, SV_SCROLL_WORD_OF_RECALL);
	p_ptr->mule_recall = (p_ptr->dun_depth && mule_recall_trip(p_ptr->mule_kind, p_ptr->mule_pouch, scroll));
	if (p_ptr->mule_recall)
	{
		p_ptr->mule_pouch -= 2 * scroll;
		strnfmt(buf, sizeof(buf), "Went by Word of Recall: two scrolls for %ld gold from the pouch.", (long)(2 * scroll));
		mule_log(p_ptr, buf);
		p_ptr->mule_timer = 0;
		msg_format(p_ptr, "Your %s reads Word of Recall and vanishes.", mule_kind_name(p_ptr->mule_kind));
		return;
	}
	if (mule_by_recall(p_ptr->mule_kind) && p_ptr->dun_depth)
	{
		strnfmt(buf, sizeof(buf), "Walked: the pouch couldn't pay for two Scrolls of Word of Recall (%ld gold).", (long)(2 * scroll));
		mule_log(p_ptr, buf);
		msg_format(p_ptr, "Your %s can't afford Word of Recall (%ld gold for two), so it walks.",
			mule_kind_name(p_ptr->mule_kind), (long)(2 * scroll));
	}

	p_ptr->mule_timer = mule_travel_secs(p_ptr->dun_depth, cfg_mule_travel_base, cfg_mule_travel_level,
		cfg_mule_time_scale, mule_is_fast(p_ptr->mule_kind));
	if (p_ptr->mule_timer)
		msg_format(p_ptr, "Your %s sets off for town (about %ld seconds each way).",
			mule_kind_name(p_ptr->mule_kind), (long)p_ptr->mule_timer);
	else msg_format(p_ptr, "Your %s heads off into town.", mule_kind_name(p_ptr->mule_kind));
}

void do_cmd_mule_send(player_type *p_ptr)
{
	int drop;

	if (!mule_here(p_ptr)) return;

	/* An assistant first collects what's worth it (one every 3 seconds) */
	if (mule_can_loot(p_ptr->mule_kind) && p_ptr->mule_autoloot && mule_worth_collecting(p_ptr, &drop))
	{
		p_ptr->mule_leaving = TRUE;
		msg_format(p_ptr, "Your %s collects what's worth taking first, then sets off.", mule_kind_name(p_ptr->mule_kind));
		return;
	}
	if (!mule_has_errands(p_ptr))
	{
		msg_format(p_ptr, "Your %s has nothing to sell or buy.", mule_kind_name(p_ptr->mule_kind));
		return;
	}
	mule_start_trip(p_ptr);
}

/*
 * Once a second while it's with you: an assistant with auto-loot on picks
 * up what you've seen (one every 3 seconds). It sets off when you've sent
 * it, or its pack is full, and nothing left beats what it carries.
 */
static void mule_with_you(player_type *p_ptr)
{
	int drop;

	if (!mule_can_loot(p_ptr->mule_kind)) return;
	if (p_ptr->new_level_flag) return;
	if (p_ptr->mule_loot_wait > 0) { p_ptr->mule_loot_wait--; return; }

	if (p_ptr->mule_autoloot && mule_collect_one(p_ptr))
	{
		int secs = mule_pickup_secs(cfg_mule_time_scale);
		p_ptr->mule_loot_wait = (secs > 1) ? secs - 1 : 0;
		return;
	}

	if (p_ptr->mule_leaving || (p_ptr->mule_autoloot && mule_heads_off(p_ptr->mule_kind, mule_count(p_ptr))))
	{
		if (mule_worth_collecting(p_ptr, &drop)) return;
		if (!mule_has_errands(p_ptr))
		{
			p_ptr->mule_leaving = FALSE;
			return;
		}
		if (!p_ptr->mule_leaving) msg_format(p_ptr, "Your %s's pack is full.", mule_kind_name(p_ptr->mule_kind));
		mule_start_trip(p_ptr);
	}
}

/*
 * Buy a mule in town (1 basic, 2 smart, 3 fast, 4 assistant, 5 arcane), or trade
 * up to a dearer one by paying the difference. Its pack, pouch, settings
 * and shopping list carry over.
 */
void do_cmd_mule_buy(player_type *p_ptr, int kind)
{
	int have = p_ptr->mule_kind;
	s32b cost = mule_trade_cost(have, kind, cfg_mule_price);

	if (kind < MULE_BASIC || kind > MULE_ARCANE)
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
		msg_format(p_ptr, "You have %s %s; you can only trade up to a dearer one.", mule_article(have), mule_kind_name(have));
		return;
	}
	if (p_ptr->au < cost)
	{
		msg_format(p_ptr, "%s %s costs %ld gold%s.", (kind == MULE_ASSISTANT || kind == MULE_ARCANE) ? "An" : "A", mule_kind_name(kind), (long)cost,
			have != MULE_NONE ? " with your old one traded in" : "");
		return;
	}

	p_ptr->au -= cost;
	p_ptr->redraw |= (PR_GOLD);
	p_ptr->mule_kind = kind;
	p_ptr->mule_state = MULE_WITH_YOU;
	p_ptr->mule_timer = 0;
	p_ptr->mule_leaving = FALSE;
	if (!mule_can_loot(kind)) p_ptr->mule_autoloot = FALSE;
	if (have == MULE_NONE) msg_format(p_ptr, "You buy %s %s for %ld gold.", mule_article(kind), mule_kind_name(kind), (long)cost);
	else msg_format(p_ptr, "You trade your %s in for %s %s (%ld gold).", mule_kind_name(have), mule_article(kind), mule_kind_name(kind), (long)cost);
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
	if (p_ptr->mule_pouch_target)
		strnfmt(line, sizeof(line), "Pouch target: %ld gold (sales refill its supplies, then top the pouch up to this; you get the rest).\n",
			(long)p_ptr->mule_pouch_target);
	else my_strcpy(line, "Pouch target: off (all sales go to you; Ctrl-A to set one).\n", sizeof(line));
	text_out(line);
	if (mule_can_loot(p_ptr->mule_kind))
		text_out(p_ptr->mule_autoloot ? "Auto-loot: on (what you walk over or have seen, one every 3 seconds).\n" : "Auto-loot: off.\n");
	if (mule_by_recall(p_ptr->mule_kind))
	{
		s32b scroll = store_mule_price(p_ptr, 4, TV_SCROLL, SV_SCROLL_WORD_OF_RECALL);
		strnfmt(line, sizeof(line), "Travel: by Word of Recall while the pouch has %ld gold for two scrolls (no ambushes); else it walks.\n",
			(long)(2 * scroll));
		text_out(line);
	}

	mule_page_heading("Supplies (restocked in town)");
	for (i = 0; i < MULE_KEEPS; i++)
	{
		int tval, sval;
		if (!mule_keep_kind(p_ptr, i, &tval, &sval))
			strnfmt(line, sizeof(line), "  %s: %d (keeps %d; no launcher, so none bought)\n", mule_keep_name[i],
				mule_supply_count(p_ptr, i), p_ptr->mule_keep[i]);
		else if (p_ptr->mule_keep[i])
			strnfmt(line, sizeof(line), "  %s: %d of %d\n", mule_keep_name[i], mule_supply_count(p_ptr, i), p_ptr->mule_keep[i]);
		else strnfmt(line, sizeof(line), "  %s: %d (none kept)\n", mule_keep_name[i], mule_supply_count(p_ptr, i));
		text_out(line);
	}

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
		msg_print(p_ptr, "Auto-loot on: it picks up weapons, armour and unknown items you walk over or have seen (one every 3 seconds).");
	else
		msg_print(p_ptr, "Auto-loot off.");
}

/* Supplies to keep: n of supply 'which' (999 = none); it buys them in town */
static void mule_set_keep(player_type *p_ptr, int which, int n)
{
	int tval, sval;

	if (p_ptr->mule_kind == MULE_NONE) { mule_prices_msg(p_ptr, "You have no mule."); return; }
	if (which == MULE_KEEP_IDENTIFY && !mule_can_identify(p_ptr->mule_kind))
	{
		msg_print(p_ptr, "Only a smart mule or an assistant reads Identify scrolls.");
		return;
	}
	if (n <= 0) return;
	if (n >= 999) n = 0;
	if (n > MULE_KEEP_MAX) n = MULE_KEEP_MAX;
	p_ptr->mule_keep[which] = n;

	if (!n) msg_format(p_ptr, "Your mule won't keep %s.", mule_keep_name[which]);
	else if (!mule_keep_kind(p_ptr, which, &tval, &sval))
		msg_format(p_ptr, "Your mule will keep %d %s, once you wield a launcher.", n, mule_keep_name[which]);
	else msg_format(p_ptr, "Your mule will keep %d %s, bought in town from its takings and pouch (it has %d).",
		n, mule_keep_name[which], mule_supply_count(p_ptr, which));
}

void do_cmd_mule_keep_identify(player_type *p_ptr, int n) { mule_set_keep(p_ptr, MULE_KEEP_IDENTIFY, n); }
void do_cmd_mule_keep_ammo(player_type *p_ptr, int n) { mule_set_keep(p_ptr, MULE_KEEP_AMMO, n); }
void do_cmd_mule_keep_food(player_type *p_ptr, int n) { mule_set_keep(p_ptr, MULE_KEEP_FOOD, n); }

/* Pouch target: sales top the pouch up to this (1 = off) */
void do_cmd_mule_pouch_target(player_type *p_ptr, int gold)
{
	if (gold <= 0) return;
	if (gold == 1) gold = 0;
	p_ptr->mule_pouch_target = gold;
	if (!gold) msg_print(p_ptr, "Pouch target off: your mule gives you all it makes.");
	else msg_format(p_ptr, "Your mule will top its pouch up to %ld gold from sales (after restocking); you get the rest.",
		(long)gold);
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
	msg_format(p_ptr, "Your %s picks up %s.", mule_kind_name(p_ptr->mule_kind), o_name);

	/* (Nearly full: it sets off from mule_with_you, once nothing it has
	 * seen beats what it carries) */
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

	if (what == MULE_SAFE || p_ptr->mule_recall) return FALSE;	/* Recall: never ambushed */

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

/* In town: identify what it should (its own Identify scrolls first, else
 * the Alchemist's price from takings and pouch), then sell
 * each item to the best-paying store, never under the floor. Artifacts
 * and things as good as what you wear come back to you. */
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

		if (!o_ptr->k_idx || p_ptr->mule_order[i] == MULE_KEEP || p_ptr->mule_order[i] == MULE_STOCK) continue;

		if (p_ptr->mule_order[i] == MULE_IDENTIFY && mule_can_identify(p_ptr->mule_kind))
		{
			if (!object_aware_p(p_ptr, o_ptr) || !object_known_p(p_ptr, o_ptr))
			{
				if (fee < 0) fee = store_identify_fee(p_ptr);
				object_desc(p_ptr, o_name, sizeof(o_name), o_ptr, TRUE, 3);
				if (mule_read_identify(p_ptr, o_ptr))
				{
					object_desc(p_ptr, o_name, sizeof(o_name), o_ptr, TRUE, 3);
					strnfmt(buf, sizeof(buf), "Read one of its Identify scrolls: %s.", o_name);
				}
				else if (mule_spend(fee, &p_ptr->mule_earned, &p_ptr->mule_pouch))
				{
					object_aware(p_ptr, o_ptr);
					object_known(o_ptr);
					object_desc(p_ptr, o_name, sizeof(o_name), o_ptr, TRUE, 3);
					strnfmt(buf, sizeof(buf), "Identified %s (%ld gold).", o_name, (long)fee);
				}
				else strnfmt(buf, sizeof(buf), "Not enough gold to identify %s (%ld gold); sold as it is.", o_name, (long)fee);
				mule_log(p_ptr, buf);
			}

			/* Artifacts, and anything as good as what you wear, come back */
			if (object_known_p(p_ptr, o_ptr) && (o_ptr->name1 || mule_great(p_ptr, o_ptr)))
			{
				object_desc(p_ptr, o_name, sizeof(o_name), o_ptr, TRUE, 3);
				strnfmt(buf, sizeof(buf), "Bringing back %s: as good as what you wear.", o_name);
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

/* In town, after selling: restock its supplies (Identify scrolls at the
 * Alchemist, ammo and rations at the General Store), paid from the
 * trip's takings first, then the pouch */
static void mule_restock(player_type *p_ptr)
{
	char o_name[80], buf[160];
	int which;

	for (which = 0; which < MULE_KEEPS; which++)
	{
		int tval, sval, need, bought = 0;
		s32b price, spent = 0;

		if (!p_ptr->mule_keep[which]) continue;
		if (!mule_keep_kind(p_ptr, which, &tval, &sval))
		{
			strnfmt(buf, sizeof(buf), "Bought no %s: you have no launcher.", mule_keep_name[which]);
			mule_log(p_ptr, buf);
			continue;
		}
		need = mule_supply_need(p_ptr, which);
		if (!need) continue;
		price = store_mule_price(p_ptr, mule_keep_store[which], tval, sval);
		if (price <= 0) continue;

		while (need > 0)
		{
			object_type o;
			int n = MIN(need, 40);	/* One stack at a time */

			/* As many as it can pay for */
			if ((s32b)n * price > p_ptr->mule_earned + p_ptr->mule_pouch)
				n = (p_ptr->mule_earned + p_ptr->mule_pouch) / price;
			if (n <= 0) break;

			object_prep(&o, lookup_kind(tval, sval));
			o.number = n;
			object_aware(p_ptr, &o);
			object_known(&o);
			if (mule_slot_for(p_ptr, &o, MULE_STOCK) < 0) break;
			mule_spend(n * price, &p_ptr->mule_earned, &p_ptr->mule_pouch);
			mule_add(p_ptr, &o, MULE_STOCK);
			bought += n;
			spent += n * price;
			need -= n;
		}

		if (bought)
		{
			object_type o;
			object_prep(&o, lookup_kind(tval, sval));
			o.number = bought;
			object_known(&o);
			object_desc(p_ptr, o_name, sizeof(o_name), &o, TRUE, 3);
			strnfmt(buf, sizeof(buf), "Bought %s from the %s for %ld gold (supplies).", o_name,
				mule_store_name[mule_keep_store[which]], (long)spent);
		}
		else strnfmt(buf, sizeof(buf), "Couldn't buy %s: not enough gold or room.", mule_keep_name[which]);
		mule_log(p_ptr, buf);
	}
}

/* Leaving town: top the pouch up to your target from the takings */
static void mule_fill_pouch(player_type *p_ptr)
{
	char buf[160];
	s32b before = p_ptr->mule_pouch;

	mule_top_up(&p_ptr->mule_earned, &p_ptr->mule_pouch, p_ptr->mule_pouch_target);
	if (p_ptr->mule_pouch == before) return;
	strnfmt(buf, sizeof(buf), "Put %ld gold in the pouch (now %ld of your %ld target).",
		(long)(p_ptr->mule_pouch - before), (long)p_ptr->mule_pouch, (long)p_ptr->mule_pouch_target);
	mule_log(p_ptr, buf);
}

/* Back with you: hand over the gold and what it brought back */
static void mule_arrive(player_type *p_ptr)
{
	int i, given = 0, left = 0, sold = 0;
	s32b gold = p_ptr->mule_earned;

	p_ptr->mule_state = MULE_WITH_YOU;
	p_ptr->mule_timer = 0;
	p_ptr->mule_earned = 0;
	p_ptr->mule_recall = FALSE;
	p_ptr->mule_loot_wait = 0;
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

	if (p_ptr->mule_kind == MULE_NONE) return;

	/* With you: an assistant collects loot, and sets off when it's done */
	if (p_ptr->mule_state == MULE_WITH_YOU)
	{
		mule_with_you(p_ptr);
		return;
	}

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
				mule_restock(p_ptr);
				mule_shop(p_ptr);
				break;

			case MULE_IN_TOWN:
				mule_fill_pouch(p_ptr);
				p_ptr->mule_state = MULE_COMING_BACK;
				p_ptr->mule_depth = p_ptr->dun_depth;
				/* (By Word of Recall: straight back, the scroll is paid for) */
				p_ptr->mule_timer = p_ptr->mule_recall ? 0 : mule_travel_secs(p_ptr->dun_depth, cfg_mule_travel_base,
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
