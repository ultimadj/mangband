/* File: test_mule.c */
/* Purpose: the pack mule's rules (src/server/mule-rules.h). The trip
 * itself is tested end to end in the server smoke test. */

#include "../../src/server/mangband.h"
#include "../../src/server/mule-rules.h"
#include "test.h"

static void test_setup(void) { }

/* Travel: 30 s plus 3 s per dungeon level each way (defaults); none from
 * town; wilderness counts by distance; the time scale shrinks it all */
static void travel_time_grows_with_depth(void)
{
	CHECK_INT(mule_travel_secs(0, 30, 3, 100, FALSE), 0);	/* In town */
	CHECK_INT(mule_travel_secs(1, 30, 3, 100, FALSE), 33);	/* 50 ft */
	CHECK_INT(mule_travel_secs(20, 30, 3, 100, FALSE), 90);	/* 1000 ft */
	CHECK_INT(mule_travel_secs(-4, 30, 3, 100, FALSE), 42);	/* Wilderness */
	CHECK_INT(mule_travel_secs(20, 30, 3, 50, FALSE), 45);	/* Half time */
	CHECK_INT(mule_travel_secs(20, 30, 3, 0, FALSE), 0);	/* Instant (tests) */
	CHECK_INT(mule_town_secs(60, 100), 60);
	CHECK_INT(mule_town_secs(60, 0), 0);
}

/* Ambushes: 1% per 250 ft (5 levels), at most 20%; none in town */
static void ambush_chance_grows_with_depth(void)
{
	CHECK_INT(mule_ambush_pct(0, 1, 20), 0);
	CHECK_INT(mule_ambush_pct(5, 1, 20), 1);	/* 250 ft */
	CHECK_INT(mule_ambush_pct(20, 1, 20), 4);	/* 1000 ft */
	CHECK_INT(mule_ambush_pct(100, 1, 20), 20);	/* 5000 ft */
	CHECK_INT(mule_ambush_pct(200, 1, 20), 20);	/* Capped */
	CHECK_INT(mule_ambush_pct(-10, 1, 20), 2);	/* Wilderness */
}

/* What an ambush does: rolls under the chance ambush; then under the
 * death chance it kills the mule, else it loses an item (or gold) */
static void ambush_results(void)
{
	CHECK_INT(mule_ambush_result(50, 20, 0, 15, TRUE), MULE_SAFE);
	CHECK_INT(mule_ambush_result(19, 20, 50, 15, TRUE), MULE_LOSE_ITEM);
	CHECK_INT(mule_ambush_result(19, 20, 50, 15, FALSE), MULE_LOSE_GOLD);
	CHECK_INT(mule_ambush_result(19, 20, 14, 15, TRUE), MULE_KILLED);
	CHECK_INT(mule_ambush_result(0, 0, 0, 15, TRUE), MULE_SAFE);	/* Town: never */
}

/* It sells to the store that pays most; stores that won't buy (-1) don't count */
static void best_offer_wins(void)
{
	s32b offers[7] = { -1, 40, 120, -1, 80, -1, 30 };
	s32b none[3] = { -1, -1, -1 };
	CHECK_INT(mule_best_offer(offers, 7), 2);
	CHECK_INT(mule_best_offer(none, 3), -1);
}

/* Floor price: default 100 gold; never sells a lot for less */
static void floor_price(void)
{
	CHECK_INT(mule_floor_of(0), 100);
	CHECK_INT(mule_floor_of(250), 250);
	CHECK(mule_offer_ok(100, 0));
	CHECK(!mule_offer_ok(99, 0));
	CHECK(mule_offer_ok(5, 1));
	CHECK(!mule_offer_ok(-1, 1));	/* Nobody buys it */
}

/* Auto-loot: weapons and armour always; potions, scrolls, devices and
 * jewellery only while unknown; never food, gold and the like */
static void autoloot_filter(void)
{
	CHECK(mule_loot_wanted(TV_SWORD, TRUE));
	CHECK(mule_loot_wanted(TV_SOFT_ARMOR, TRUE));
	CHECK(mule_loot_wanted(TV_ARROW, TRUE));
	CHECK(mule_loot_wanted(TV_POTION, FALSE));
	CHECK(!mule_loot_wanted(TV_POTION, TRUE));
	CHECK(mule_loot_wanted(TV_RING, FALSE));
	CHECK(!mule_loot_wanted(TV_SCROLL, TRUE));
	CHECK(!mule_loot_wanted(TV_FOOD, FALSE));
	CHECK(!mule_loot_wanted(TV_GOLD, FALSE));
}

/* Shopping list: the name contains the words (any case), at or under the
 * price, and there are some left to buy */
static void shopping_list_matches(void)
{
	mule_want w;
	WIPE(&w, mule_want);
	my_strcpy(w.name, "speed", sizeof(w.name));
	w.max_price = 50000;
	w.qty = 1;
	CHECK(mule_want_matches(&w, "a Ring of Speed <+5>", 40000));
	CHECK(mule_want_matches(&w, "a Ring of Speed <+5>", 50000));
	CHECK(!mule_want_matches(&w, "a Ring of Speed <+5>", 50001));
	CHECK(!mule_want_matches(&w, "a Potion of Healing", 100));
	w.qty = 0;
	CHECK(!mule_want_matches(&w, "a Ring of Speed <+5>", 100));	/* Bought already */
	w.qty = 1;
	w.name[0] = '\0';
	CHECK(!mule_want_matches(&w, "a Ring of Speed <+5>", 100));	/* Unused entry */
}

/* #35: prices 100 / 500 / 1,000 / 2,000; your first mule costs its price,
 * trading up costs the difference, and there's no trading down */
static void mule_prices_and_trading_up(void)
{
	s32b prices[MULE_KINDS] = { 0, 100, 500, 1000, 2000, 4000 };

	CHECK_INT(mule_trade_cost(MULE_NONE, MULE_BASIC, prices), 100);
	CHECK_INT(mule_trade_cost(MULE_NONE, MULE_SMART, prices), 500);
	CHECK_INT(mule_trade_cost(MULE_NONE, MULE_FAST, prices), 1000);
	CHECK_INT(mule_trade_cost(MULE_NONE, MULE_ASSISTANT, prices), 2000);
	CHECK_INT(mule_trade_cost(MULE_BASIC, MULE_SMART, prices), 400);
	CHECK_INT(mule_trade_cost(MULE_SMART, MULE_ASSISTANT, prices), 1500);
	CHECK_INT(mule_trade_cost(MULE_SMART, MULE_FAST, prices), 500);
	CHECK_INT(mule_trade_cost(MULE_FAST, MULE_SMART, prices), -1);	/* Cheaper */
	CHECK_INT(mule_trade_cost(MULE_BASIC, MULE_BASIC, prices), -1);	/* Same */
	CHECK_INT(mule_trade_cost(MULE_ASSISTANT, MULE_ASSISTANT, prices), -1);
	CHECK_INT(mule_trade_cost(MULE_NONE, 6, prices), -1);	/* No such mule */
	CHECK_INT(mule_trade_cost(MULE_NONE, MULE_NONE, prices), -1);
}

/* #35: what each kind does: smart and assistant identify; fast and
 * assistant travel in half the time (town time is the same); only the
 * assistant picks things up */
static void mule_kinds_abilities(void)
{
	CHECK(!mule_can_identify(MULE_BASIC));
	CHECK(mule_can_identify(MULE_SMART));
	CHECK(!mule_can_identify(MULE_FAST));
	CHECK(mule_can_identify(MULE_ASSISTANT));

	CHECK(!mule_is_fast(MULE_BASIC));
	CHECK(!mule_is_fast(MULE_SMART));
	CHECK(mule_is_fast(MULE_FAST));
	CHECK(mule_is_fast(MULE_ASSISTANT));
	CHECK_INT(mule_travel_secs(20, 30, 3, 100, TRUE), 45);	/* 90 halved */
	CHECK_INT(mule_travel_secs(0, 30, 3, 100, TRUE), 0);

	CHECK(!mule_can_loot(MULE_BASIC));
	CHECK(!mule_can_loot(MULE_SMART));
	CHECK(!mule_can_loot(MULE_FAST));
	CHECK(mule_can_loot(MULE_ASSISTANT));

	CHECK_STR(mule_kind_name(MULE_SMART), "smart mule");
	CHECK_STR(mule_kind_name(MULE_ASSISTANT), "assistant");
}

/* #35: an assistant heads off by itself when its pack is nearly full
 * (two slots left); other mules wait to be sent */
static void assistant_heads_off_when_nearly_full(void)
{
	CHECK(!mule_heads_off(MULE_ASSISTANT, MULE_PACK - 3));
	CHECK(mule_heads_off(MULE_ASSISTANT, MULE_PACK - 2));
	CHECK(mule_heads_off(MULE_ASSISTANT, MULE_PACK));
	CHECK(!mule_heads_off(MULE_SMART, MULE_PACK));
	CHECK(!mule_heads_off(MULE_FAST, MULE_PACK));
}

/* #40: "Buy or trade up" is a menu of the four mules with their prices
 * (the client shows options split at '|') */
static void buy_prompt_is_a_priced_menu(void)
{
	s32b prices[MULE_KINDS] = { 0, 100, 500, 1000, 2000, 4000 };
	char buf[MSG_LEN];
	int bars = 0;
	cptr p;

	mule_buy_prompt(buf, sizeof(buf), prices);
	for (p = buf; *p; p++) if (*p == '|') bars++;
	CHECK_INT(bars, 5);
	CHECK(!strncmp(buf, "Buy which mule?|", 16));
	CHECK(strstr(buf, "|Basic mule: sells (100 gold)") != NULL);
	CHECK(strstr(buf, "|Smart mule: also identifies (500 gold)") != NULL);
	CHECK(strstr(buf, "(1000 gold)") != NULL);
	CHECK(strstr(buf, "(2000 gold)") != NULL);
	CHECK(strlen(buf) < MSG_LEN - 1);

	CHECK(strstr(buf, "|Arcane assistant: travels by Recall (4000 gold)") != NULL);

	prices[MULE_SMART] = 750;	/* Follows the config */
	mule_buy_prompt(buf, sizeof(buf), prices);
	CHECK(strstr(buf, "(750 gold)") != NULL);
}

/* #49: the arcane assistant costs 4,000 (2,000 more than an assistant),
 * does all an assistant does, and travels by Word of Recall */
static void arcane_assistant(void)
{
	s32b prices[MULE_KINDS] = { 0, 100, 500, 1000, 2000, 4000 };

	CHECK_INT(mule_trade_cost(MULE_NONE, MULE_ARCANE, prices), 4000);
	CHECK_INT(mule_trade_cost(MULE_ASSISTANT, MULE_ARCANE, prices), 2000);
	CHECK_INT(mule_trade_cost(MULE_ARCANE, MULE_ASSISTANT, prices), -1);
	CHECK_INT(mule_trade_cost(MULE_NONE, 6, prices), -1);
	CHECK(mule_can_identify(MULE_ARCANE));
	CHECK(mule_is_fast(MULE_ARCANE));
	CHECK(mule_can_loot(MULE_ARCANE));
	CHECK(mule_by_recall(MULE_ARCANE));
	CHECK(!mule_by_recall(MULE_ASSISTANT));
	CHECK_STR(mule_kind_name(MULE_ARCANE), "arcane assistant");
}

/* #49: it goes by Recall when the pouch pays for two scrolls (there and
 * back); otherwise it walks, ambushes and all */
static void arcane_recall_needs_two_scrolls(void)
{
	CHECK(mule_recall_trip(MULE_ARCANE, 300, 150));
	CHECK(mule_recall_trip(MULE_ARCANE, 1000, 150));
	CHECK(!mule_recall_trip(MULE_ARCANE, 299, 150));
	CHECK(!mule_recall_trip(MULE_ARCANE, 1000, -1));	/* No price */
	CHECK(!mule_recall_trip(MULE_ASSISTANT, 1000, 150));
}

/* #45: an assistant picks up one seen item every 3 seconds (scaled like
 * trip times; the smoke test runs at scale 0) */
static void pickup_every_three_seconds(void)
{
	CHECK_INT(mule_pickup_secs(100), 3);
	CHECK_INT(mule_pickup_secs(200), 6);
	CHECK_INT(mule_pickup_secs(0), 0);
}

/* #48: full, it swaps its cheapest thing for a seen item worth more (the
 * excellent sword for the pebbles), never for one worth the same or less */
static void swaps_only_for_something_better(void)
{
	CHECK(mule_worth_swap(5000, 2));
	CHECK(!mule_worth_swap(2, 2));
	CHECK(!mule_worth_swap(1, 2));
}

/* #45: "great" = as good as or better than what you wear in that slot, or
 * the slot is empty: it goes to you */
static void great_means_as_good_as_what_you_wear(void)
{
	CHECK(mule_is_upgrade(500, 300, TRUE));
	CHECK(mule_is_upgrade(300, 300, TRUE));	/* Equal counts */
	CHECK(!mule_is_upgrade(299, 300, TRUE));
	CHECK(mule_is_upgrade(10, 0, FALSE));	/* Nothing worn there */
}

/* #46, #47: it buys supplies up to the count it keeps */
static void supplies_restock_to_the_count(void)
{
	CHECK_INT(mule_stock_need(20, 0), 20);
	CHECK_INT(mule_stock_need(20, 13), 7);
	CHECK_INT(mule_stock_need(20, 20), 0);
	CHECK_INT(mule_stock_need(20, 25), 0);
	CHECK_INT(mule_stock_need(0, 5), 0);	/* None kept */
}

/* #46: supplies are paid from the trip's takings first, then the pouch;
 * nothing is paid if both together fall short */
static void supplies_paid_from_takings_then_pouch(void)
{
	s32b earned = 500, pouch = 1000;
	CHECK(mule_spend(300, &earned, &pouch));
	CHECK_INT(earned, 200);
	CHECK_INT(pouch, 1000);
	CHECK(mule_spend(700, &earned, &pouch));
	CHECK_INT(earned, 0);
	CHECK_INT(pouch, 500);
	CHECK(!mule_spend(501, &earned, &pouch));
	CHECK_INT(pouch, 500);
}

/* #46: leaving town, the takings top the pouch up to the target (e.g.
 * 4,000); you get the rest. No target, or a pouch above it: all yours. */
static void pouch_target_comes_before_your_share(void)
{
	s32b earned = 3000, pouch = 2500;
	mule_top_up(&earned, &pouch, 4000);
	CHECK_INT(pouch, 4000);
	CHECK_INT(earned, 1500);	/* Paid to you */

	earned = 1000; pouch = 0;
	mule_top_up(&earned, &pouch, 4000);
	CHECK_INT(pouch, 1000);
	CHECK_INT(earned, 0);

	earned = 1000; pouch = 5000;
	mule_top_up(&earned, &pouch, 4000);
	CHECK_INT(pouch, 5000);
	CHECK_INT(earned, 1000);

	earned = 1000; pouch = 0;
	mule_top_up(&earned, &pouch, 0);	/* Off */
	CHECK_INT(pouch, 0);
	CHECK_INT(earned, 1000);
}

int main(void)
{
	RUN(arcane_assistant);
	RUN(arcane_recall_needs_two_scrolls);
	RUN(pickup_every_three_seconds);
	RUN(swaps_only_for_something_better);
	RUN(great_means_as_good_as_what_you_wear);
	RUN(supplies_restock_to_the_count);
	RUN(supplies_paid_from_takings_then_pouch);
	RUN(pouch_target_comes_before_your_share);
	RUN(buy_prompt_is_a_priced_menu);
	RUN(mule_prices_and_trading_up);
	RUN(mule_kinds_abilities);
	RUN(assistant_heads_off_when_nearly_full);
	RUN(travel_time_grows_with_depth);
	RUN(ambush_chance_grows_with_depth);
	RUN(ambush_results);
	RUN(best_offer_wins);
	RUN(floor_price);
	RUN(autoloot_filter);
	RUN(shopping_list_matches);
	return test_report("mule");
}
