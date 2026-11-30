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
	CHECK_INT(mule_travel_secs(0, 30, 3, 100), 0);	/* In town */
	CHECK_INT(mule_travel_secs(1, 30, 3, 100), 33);	/* 50 ft */
	CHECK_INT(mule_travel_secs(20, 30, 3, 100), 90);	/* 1000 ft */
	CHECK_INT(mule_travel_secs(-4, 30, 3, 100), 42);	/* Wilderness */
	CHECK_INT(mule_travel_secs(20, 30, 3, 50), 45);	/* Half time */
	CHECK_INT(mule_travel_secs(20, 30, 3, 0), 0);	/* Instant (tests) */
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

int main(void)
{
	RUN(travel_time_grows_with_depth);
	RUN(ambush_chance_grows_with_depth);
	RUN(ambush_results);
	RUN(best_offer_wins);
	RUN(floor_price);
	RUN(autoloot_filter);
	RUN(shopping_list_matches);
	return test_report("mule");
}
