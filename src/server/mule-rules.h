/* File: mule-rules.h */
/* Purpose: the pack mule's rules, as plain functions (mule.c, and tests).
 *
 * Times are in seconds, depths in dungeon levels (50 ft each; wilderness
 * levels are negative and count by distance), money in gold.
 */

#ifndef INCLUDED_MULE_RULES_H
#define INCLUDED_MULE_RULES_H

/* Default floor price: the mule won't sell a lot for less */
#define MULE_DEFAULT_FLOOR	100

/*** Kinds of mule ***/

/* What each kind can do */
static bool mule_can_identify(int kind) { return (kind == MULE_SMART || kind == MULE_ASSISTANT); }
static bool mule_is_fast(int kind)      { return (kind == MULE_FAST || kind == MULE_ASSISTANT); }
static bool mule_can_loot(int kind)     { return (kind == MULE_ASSISTANT); }

static cptr mule_kind_name(int kind)
{
	switch (kind)
	{
		case MULE_BASIC: return "basic mule";
		case MULE_SMART: return "smart mule";
		case MULE_FAST: return "fast mule";
		case MULE_ASSISTANT: return "assistant";
	}
	return "mule";
}

/* Gold to get mule 'want' when you have 'have' (MULE_NONE = buying your
 * first): its price, or the difference when trading up. -1 if not
 * allowed (no such mule, or not a step up in price). */
static s32b mule_trade_cost(int have, int want, const s32b *prices)
{
	if (want < MULE_BASIC || want > MULE_ASSISTANT) return -1;
	if (have < MULE_BASIC || have > MULE_ASSISTANT) return prices[want];
	if (prices[want] <= prices[have]) return -1;
	return prices[want] - prices[have];
}

/*
 * The "Buy a mule" prompt the client shows as a menu: a title, then one
 * option per kind with its price, separated by '|' (the client sends the
 * number of the option chosen, 1-4). Built from the configured prices.
 */
static void mule_buy_prompt(char *buf, size_t len, const s32b *prices)
{
	strnfmt(buf, len,
		"Buy which mule?"
		"|Basic mule: sells (%ld gold)"
		"|Smart mule: also identifies (%ld gold)"
		"|Fast mule: half the travel time (%ld gold)"
		"|Assistant: smart, fast, picks things up (%ld gold)",
		(long)prices[MULE_BASIC], (long)prices[MULE_SMART],
		(long)prices[MULE_FAST], (long)prices[MULE_ASSISTANT]);
}

/* An assistant sets off by itself once its pack is nearly full */
static bool mule_heads_off(int kind, int used)
{
	return (mule_can_loot(kind) && used >= MULE_PACK - 2);
}

/* One way between depth 'depth' and town: base + per_level per level,
 * scaled by 'scale' percent (the config's MULE_TIME_SCALE); fast mules
 * take half the time */
static int mule_travel_secs(int depth, int base, int per_level, int scale, bool fast)
{
	int levels = (depth < 0) ? -depth : depth;
	int secs;
	if (!depth) return 0;	/* Already in town */
	secs = ((base + per_level * levels) * scale) / 100;
	return fast ? secs / 2 : secs;
}

/* Time spent in town (selling, identifying, shopping) */
static int mule_town_secs(int town, int scale)
{
	return (town * scale) / 100;
}

/* Chance (percent) of an ambush on a leg from depth 'depth': 'per_250ft'
 * percent per 250 ft (5 levels), at most 'max' */
static int mule_ambush_pct(int depth, int per_250ft, int max)
{
	int levels = (depth < 0) ? -depth : depth;
	int pct = (levels * per_250ft) / 5;
	return (pct > max) ? max : pct;
}

/* What an ambush does, from two percentile rolls (0-99): 'roll' below
 * 'chance' means an ambush; then 'harm' below 'death' kills the mule,
 * else it loses an item (or, carrying none, some gold) */
#define MULE_SAFE     	0
#define MULE_LOSE_ITEM	1
#define MULE_LOSE_GOLD	2
#define MULE_KILLED   	3
static int mule_ambush_result(int roll, int chance, int harm, int death, bool has_items)
{
	if (roll >= chance) return MULE_SAFE;
	if (harm < death) return MULE_KILLED;
	return has_items ? MULE_LOSE_ITEM : MULE_LOSE_GOLD;
}

/* Best of the stores' offers (-1 = won't buy): its index, or -1 */
static int mule_best_offer(const s32b *offers, int n)
{
	int i, best = -1;
	for (i = 0; i < n; i++)
	{
		if (offers[i] < 0) continue;
		if (best < 0 || offers[i] > offers[best]) best = i;
	}
	return best;
}

/* The floor actually used (0 = the default) */
static s32b mule_floor_of(s32b floor)
{
	return floor > 0 ? floor : MULE_DEFAULT_FLOOR;
}

/* Is an offer for a whole lot good enough to sell? */
static bool mule_offer_ok(s32b offer, s32b floor)
{
	return (offer >= 0 && offer >= mule_floor_of(floor));
}

/* Auto-loot: weapons, armour, and potions, scrolls, magic devices and
 * jewellery you don't know yet ('aware' = you know what kind it is) */
static bool mule_loot_wanted(int tval, bool aware)
{
	switch (tval)
	{
		case TV_SHOT: case TV_ARROW: case TV_BOLT: case TV_BOW:
		case TV_DIGGING: case TV_HAFTED: case TV_POLEARM: case TV_SWORD:
		case TV_BOOTS: case TV_GLOVES: case TV_HELM: case TV_CROWN:
		case TV_SHIELD: case TV_CLOAK: case TV_SOFT_ARMOR: case TV_HARD_ARMOR:
		case TV_DRAG_ARMOR:
			return TRUE;
		case TV_POTION: case TV_SCROLL: case TV_WAND: case TV_STAFF:
		case TV_ROD: case TV_RING: case TV_AMULET:
			return !aware;
	}
	return FALSE;
}

/* Does a shopping list entry want an item called 'name' at 'price'? */
static bool mule_want_matches(const mule_want *w, cptr name, s32b price)
{
	if (!w->name[0] || !w->qty) return FALSE;
	if (price > w->max_price) return FALSE;
	return my_stristr(name, w->name) ? TRUE : FALSE;
}

#endif /* INCLUDED_MULE_RULES_H */
