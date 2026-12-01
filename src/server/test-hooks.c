/* File: test-hooks.c */
/* Purpose: commands for automated tests (tests/scenario), never for play.
 *
 * Off unless the server's config sets TEST_COMMANDS = true, and even then
 * only for clients connecting from this machine (127.x). A test client
 * sends them as chat starting with "/test ", e.g. "/test gold 5000". Each
 * answers with messages starting "TEST " that the test can read:
 *
 *   gold N                  set your gold
 *   hp N                    set your maximum and current hit points
 *   invuln N                invulnerable for N game turns (monsters can't hurt you)
 *   depth N                 Word of Recall down to depth N next turn
 *   strip                   remove everything you wear (deleted)
 *   wear TVAL SVAL          wear a plain new item of that kind
 *   item TVAL SVAL DX DY [SEEN]  put a plain new item on the floor near you, at
 *                           (x+DX, y+DY) or the nearest free floor, as if
 *                           you'd seen it (SEEN 0: you haven't)
 *   mule KIND               set your mule's kind (0 none .. 5 arcane), with you
 *   pouch N                 set the mule's pouch
 *   autoloot 0|1            mule auto-loot
 *   fill N TVAL SVAL        put N single items (separate slots) in its pack, to sell
 *   mstock N                give the mule N Identify scrolls (its supplies)
 *   status                  "TEST mule kind=.. state=.. ..." (one line)
 *   pack                    "TEST pack <slot> <order> <name>" per item
 *   inven                   "TEST inven <slot> <name>" per item
 *   floor                   "TEST floor <o_idx> <x> <y> <name>" per item on your level
 *   ledger                  "TEST ledger <line>" per line of the last trip
 */

#include "mangband.h"

/* Is the connection from this machine? */
static bool test_local(connection_type *ct)
{
	return (ct && !strncmp(ct->host_addr, "127.", 4));
}

static void test_say(player_type *p_ptr, cptr text)
{
	msg_format(p_ptr, "TEST %s", text);
}

/* A plain new item of a kind, or FALSE */
static bool test_make(object_type *o_ptr, int tval, int sval)
{
	int k_idx = lookup_kind(tval, sval);
	if (!k_idx) return FALSE;
	object_prep(o_ptr, k_idx);
	o_ptr->number = 1;
	return TRUE;
}

/* Put o_ptr on free floor near (y, x) on your level, seen by you only */
static int test_place(player_type *p_ptr, object_type *o_ptr, int y, int x)
{
	int Depth = p_ptr->dun_depth, d, dy, dx, o_idx, i;

	for (d = 0; d < 10; d++)
	{
		for (dy = -d; dy <= d; dy++)
		for (dx = -d; dx <= d; dx++)
		{
			int ny = y + dy, nx = x + dx;
			if (!in_bounds(Depth, ny, nx)) continue;
			if (!cave_clean_bold(Depth, ny, nx)) continue;
			if (ny == p_ptr->py && nx == p_ptr->px) continue;

			o_idx = o_pop();
			if (!o_idx) return 0;
			o_list[o_idx] = *o_ptr;
			o_list[o_idx].iy = ny;
			o_list[o_idx].ix = nx;
			o_list[o_idx].dun_depth = Depth;
			cave[Depth][ny][nx].o_idx = o_idx;
			for (i = 1; i <= NumPlayers; i++) Players[i]->obj_vis[o_idx] = FALSE;
			p_ptr->obj_vis[o_idx] = TRUE;
			everyone_lite_spot(Depth, ny, nx);
			return o_idx;
		}
	}
	return 0;
}

static cptr test_order_name(int order)
{
	switch (order)
	{
		case MULE_SELL: return "sell";
		case MULE_IDENTIFY: return "identify";
		case MULE_KEEP: return "keep";
		case MULE_STOCK: return "stock";
	}
	return "?";
}

/* Handle "/test ..." chat. TRUE if it was a test command (handled). */
bool test_command(connection_type *ct, player_type *p_ptr, cptr text)
{
	char cmd[20], buf[200], o_name[80];
	int a = 0, b = 0, c = 0, d = 0, e = 1, i, n;

	if (strncmp(text, "/test ", 6)) return FALSE;
	if (!cfg_test_commands || !test_local(ct)) return FALSE;

	cmd[0] = '\0';
	n = sscanf(text + 6, "%19s %d %d %d %d %d", cmd, &a, &b, &c, &d, &e);
	if (n < 1) return TRUE;

	if (!strcmp(cmd, "gold"))
	{
		p_ptr->au = a;
		p_ptr->redraw |= (PR_GOLD);
		test_say(p_ptr, format("gold %d", a));
	}
	else if (!strcmp(cmd, "hp"))
	{
		p_ptr->mhp = p_ptr->chp = a;
		p_ptr->redraw |= (PR_HP);
		test_say(p_ptr, format("hp %d", a));
	}
	else if (!strcmp(cmd, "invuln"))
	{
		set_invuln(p_ptr, a);
		test_say(p_ptr, format("invulnerable for %d turns", a));
	}
	else if (!strcmp(cmd, "depth"))
	{
		p_ptr->recall_depth = a;
		if (p_ptr->max_dlv < a) p_ptr->max_dlv = a;
		p_ptr->word_recall = 1;
		test_say(p_ptr, format("recall to %d", a));
	}
	else if (!strcmp(cmd, "strip"))
	{
		for (i = INVEN_WIELD; i < INVEN_TOTAL; i++) invwipe(&p_ptr->inventory[i]);
		p_ptr->update |= (PU_BONUS | PU_TORCH | PU_MANA);
		p_ptr->window |= (PW_EQUIP | PW_PLAYER);
		test_say(p_ptr, "stripped");
	}
	else if (!strcmp(cmd, "wear"))
	{
		object_type o;
		int slot;
		if (!test_make(&o, a, b)) { test_say(p_ptr, "no such item"); return TRUE; }
		object_aware(p_ptr, &o);
		object_known(&o);
		slot = wield_slot(p_ptr, &o);
		if (slot < INVEN_WIELD) { test_say(p_ptr, "can't wear that"); return TRUE; }
		p_ptr->inventory[slot] = o;
		p_ptr->update |= (PU_BONUS | PU_TORCH | PU_MANA);
		p_ptr->window |= (PW_EQUIP | PW_PLAYER);
		object_desc(p_ptr, o_name, sizeof(o_name), &o, TRUE, 3);
		test_say(p_ptr, format("wearing %s", o_name));
	}
	else if (!strcmp(cmd, "item"))
	{
		object_type o;
		int o_idx;
		if (!test_make(&o, a, b)) { test_say(p_ptr, "no such item"); return TRUE; }
		o_idx = test_place(p_ptr, &o, p_ptr->py + d, p_ptr->px + c);
		if (o_idx && !e) p_ptr->obj_vis[o_idx] = FALSE;	/* Not seen */
		if (!o_idx) { test_say(p_ptr, "no room"); return TRUE; }
		object_desc(p_ptr, o_name, sizeof(o_name), &o_list[o_idx], TRUE, 3);
		test_say(p_ptr, format("item %d %d %d %s", o_idx, o_list[o_idx].ix, o_list[o_idx].iy, o_name));
	}
	else if (!strcmp(cmd, "mule"))
	{
		if (a < MULE_NONE || a > MULE_ARCANE) { test_say(p_ptr, "no such mule"); return TRUE; }
		p_ptr->mule_kind = a;
		p_ptr->mule_state = MULE_WITH_YOU;
		p_ptr->mule_timer = 0;
		test_say(p_ptr, format("mule %d", a));
	}
	else if (!strcmp(cmd, "pouch"))
	{
		p_ptr->mule_pouch = a;
		test_say(p_ptr, format("pouch %d", a));
	}
	else if (!strcmp(cmd, "autoloot"))
	{
		p_ptr->mule_autoloot = a ? TRUE : FALSE;
		test_say(p_ptr, format("autoloot %d", a ? 1 : 0));
	}
	else if (!strcmp(cmd, "fill"))
	{
		int put = 0;
		for (i = 0; i < MULE_PACK && put < a; i++)
		{
			object_type o;
			if (p_ptr->mule_inven[i].k_idx) continue;
			if (!test_make(&o, b, c)) break;
			p_ptr->mule_inven[i] = o;
			p_ptr->mule_order[i] = MULE_SELL;
			put++;
		}
		test_say(p_ptr, format("filled %d", put));
	}
	else if (!strcmp(cmd, "mstock"))
	{
		object_type o;
		for (i = 0; i < MULE_PACK; i++) if (!p_ptr->mule_inven[i].k_idx) break;
		if (i == MULE_PACK || !test_make(&o, TV_SCROLL, SV_SCROLL_IDENTIFY)) { test_say(p_ptr, "no room"); return TRUE; }
		o.number = a;
		object_aware(p_ptr, &o);
		object_known(&o);
		p_ptr->mule_inven[i] = o;
		p_ptr->mule_order[i] = MULE_STOCK;
		test_say(p_ptr, format("mstock %d", a));
	}
	else if (!strcmp(cmd, "status"))
	{
		int count = 0, inven = 0;
		for (i = 0; i < MULE_PACK; i++) if (p_ptr->mule_inven[i].k_idx) count++;
		for (i = 0; i < INVEN_PACK; i++) if (p_ptr->inventory[i].k_idx) inven++;
		strnfmt(buf, sizeof(buf), "mule kind=%d state=%d timer=%ld pouch=%ld earned=%ld count=%d leaving=%d recall=%d autoloot=%d depth=%d au=%ld inven=%d",
			p_ptr->mule_kind, p_ptr->mule_state, (long)p_ptr->mule_timer, (long)p_ptr->mule_pouch,
			(long)p_ptr->mule_earned, count, p_ptr->mule_leaving ? 1 : 0, p_ptr->mule_recall ? 1 : 0,
			p_ptr->mule_autoloot ? 1 : 0, p_ptr->dun_depth, (long)p_ptr->au, inven);
		test_say(p_ptr, buf);
	}
	else if (!strcmp(cmd, "pack"))
	{
		for (i = 0; i < MULE_PACK; i++)
		{
			if (!p_ptr->mule_inven[i].k_idx) continue;
			object_desc(p_ptr, o_name, sizeof(o_name), &p_ptr->mule_inven[i], TRUE, 3);
			test_say(p_ptr, format("pack %d %s %s", i, test_order_name(p_ptr->mule_order[i]), o_name));
		}
		test_say(p_ptr, "pack end");
	}
	else if (!strcmp(cmd, "inven"))
	{
		for (i = 0; i < INVEN_TOTAL; i++)
		{
			if (!p_ptr->inventory[i].k_idx) continue;
			object_desc(p_ptr, o_name, sizeof(o_name), &p_ptr->inventory[i], TRUE, 3);
			test_say(p_ptr, format("inven %d %s", i, o_name));
		}
		test_say(p_ptr, "inven end");
	}
	else if (!strcmp(cmd, "floor"))
	{
		for (i = 1; i < o_max; i++)
		{
			object_type *o_ptr = &o_list[i];
			if (!o_ptr->k_idx || o_ptr->held_m_idx || o_ptr->dun_depth != p_ptr->dun_depth) continue;
			object_desc(p_ptr, o_name, sizeof(o_name), o_ptr, TRUE, 3);
			test_say(p_ptr, format("floor %d %d %d %s%s", i, o_ptr->ix, o_ptr->iy, o_name,
				p_ptr->obj_vis[i] ? "" : " (unseen)"));
		}
		test_say(p_ptr, "floor end");
	}
	else if (!strcmp(cmd, "ledger"))
	{
		for (i = 0; i < p_ptr->mule_ledger_n; i++) test_say(p_ptr, format("ledger %s", p_ptr->mule_ledger[i]));
		test_say(p_ptr, "ledger end");
	}
	else test_say(p_ptr, format("unknown command %s", cmd));

	return TRUE;
}
