/* File: c-agent.c */
/* Purpose: the agent bridge: an MCP server (docs/agent-api.md) so a Claude
 * session on this PC can read the game and steer the character, and the
 * local autopilot modes it switches between.
 *
 * Off unless enabled (--agent on the command line, or [Agent] enabled=1 in
 * the INI). It listens on 127.0.0.1 only (port 18450, or --agentport /
 * [Agent] port), and refuses requests whose Host or Origin isn't this PC,
 * so neither other machines nor web pages can reach it.
 *
 * Everything runs from agent_poll(), which the client calls from its
 * network loop (many times a second, also while it waits for a key): it
 * answers requests and plays the current mode a step at a time, sending
 * the same keys a player would.
 */

#include "c-angband.h"

#ifdef WINDOWS
# ifndef WIN32_LEAN_AND_MEAN
#  define WIN32_LEAN_AND_MEAN
# endif
# include <winsock2.h>
# include <ws2tcpip.h>
# define AGENT_WOULDBLOCK(e) ((e) == WSAEWOULDBLOCK)
# define agent_sockerr WSAGetLastError()
typedef SOCKET agent_sock;
# define AGENT_BADSOCK INVALID_SOCKET
#else
# include <sys/socket.h>
# include <netinet/in.h>
# include <arpa/inet.h>
# include <fcntl.h>
# include <errno.h>
# include <unistd.h>
# include <sys/time.h>
# define AGENT_WOULDBLOCK(e) ((e) == EWOULDBLOCK || (e) == EAGAIN)
# define agent_sockerr errno
# define closesocket close
typedef int agent_sock;
# define AGENT_BADSOCK (-1)
#endif

#define AGENT_DEFAULT_PORT 18450
#define AGENT_MAX_CONN 4
#define AGENT_BUF 32768

bool agent_enabled = FALSE;
bool agent_at_command = FALSE;	/* The game loop is between commands (set in c-init.c) */
static int agent_port = AGENT_DEFAULT_PORT;
#ifdef WINDOWS
static VOID CALLBACK agent_timer(HWND hwnd, UINT msg, UINT_PTR id, DWORD time);
#endif
static long agent_polls = 0;	/* Times agent_poll ran (diagnostics) */
cptr agent_where = "start";	/* Which loop the client was last in (diagnostics) */
long agent_netloops = 0;	/* Network loop passes (diagnostics) */
static agent_sock agent_listen = AGENT_BADSOCK;

typedef struct agent_conn
{
	agent_sock fd;
	char in[AGENT_BUF];
	int in_len;
	char *out;
	int out_len, out_pos;
} agent_conn;

static agent_conn agent_conns[AGENT_MAX_CONN];

/* Milliseconds (wraps; only differences matter) */
static u32b agent_ms(void)
{
#ifdef WINDOWS
	return (u32b)GetTickCount();
#else
	struct timeval tv;
	gettimeofday(&tv, NULL);
	return (u32b)(tv.tv_sec * 1000 + tv.tv_usec / 1000);
#endif
}


/*** Text building ***/

typedef struct sbuf { char *s; int len, max; } sbuf;

static void sb_init(sbuf *b) { b->max = 4096; b->len = 0; b->s = (char *)malloc(b->max); b->s[0] = '\0'; }
static void sb_free(sbuf *b) { free(b->s); b->s = NULL; }

static void sb_addn(sbuf *b, cptr t, int n)
{
	if (b->len + n + 1 > b->max)
	{
		while (b->len + n + 1 > b->max) b->max *= 2;
		b->s = (char *)realloc(b->s, b->max);
	}
	memcpy(b->s + b->len, t, n);
	b->len += n;
	b->s[b->len] = '\0';
}
static void sb_add(sbuf *b, cptr t) { sb_addn(b, t, strlen(t)); }

static void sb_addf(sbuf *b, cptr fmt, ...)
{
	char tmp[1024];
	va_list vp;
	va_start(vp, fmt);
	vstrnfmt(tmp, sizeof(tmp), fmt, vp);
	va_end(vp);
	sb_add(b, tmp);
}

/* A JSON string literal */
static void sb_json_str(sbuf *b, cptr t)
{
	sb_add(b, "\"");
	for (; t && *t; t++)
	{
		unsigned char c = (unsigned char)*t;
		if (c == '"') sb_add(b, "\\\"");
		else if (c == '\\') sb_add(b, "\\\\");
		else if (c == '\n') sb_add(b, "\\n");
		else if (c == '\r') sb_add(b, "\\r");
		else if (c == '\t') sb_add(b, "\\t");
		else if (c < 32 || c > 126) sb_addf(b, "\\u%04x", c);
		else sb_addn(b, (cptr)&c, 1);
	}
	sb_add(b, "\"");
}


/*** A small JSON reader (requests are small) ***/

#define JV_NULL 0
#define JV_BOOL 1
#define JV_NUM 2
#define JV_STR 3
#define JV_ARR 4
#define JV_OBJ 5

typedef struct jv
{
	byte type;
	char *key;
	char *s;
	double n;
	struct jv *child, *next;
} jv;

static jv jpool[512];
static int jpool_n;
static char jstr[AGENT_BUF];
static int jstr_n;

static jv *jv_new(byte type)
{
	jv *v;
	if (jpool_n >= 512) return NULL;
	v = &jpool[jpool_n++];
	memset(v, 0, sizeof(*v));
	v->type = type;
	return v;
}

static void j_ws(cptr *p) { while (**p == ' ' || **p == '\t' || **p == '\r' || **p == '\n') (*p)++; }

static char *j_string(cptr *p)
{
	char *start = &jstr[jstr_n];
	if (**p != '"') return NULL;
	(*p)++;
	while (**p && **p != '"' && jstr_n < AGENT_BUF - 2)
	{
		char c = **p;
		if (c == '\\')
		{
			(*p)++;
			c = **p;
			switch (c)
			{
				case 'n': c = '\n'; break;
				case 'r': c = '\r'; break;
				case 't': c = '\t'; break;
				case 'b': c = '\b'; break;
				case 'f': c = '\f'; break;
				case 'u':
				{
					int i, code = 0;
					for (i = 1; i <= 4 && (*p)[i]; i++)
					{
						char h = (*p)[i];
						code = code * 16 + (isdigit((unsigned char)h) ? h - '0' : (tolower((unsigned char)h) - 'a' + 10));
					}
					(*p) += 4;
					c = (code > 0 && code < 128) ? (char)code : '?';
					break;
				}
				default: break;	/* " \ / */
			}
		}
		jstr[jstr_n++] = c;
		(*p)++;
	}
	if (**p == '"') (*p)++;
	jstr[jstr_n++] = '\0';
	return start;
}

static jv *j_value(cptr *p)
{
	jv *v;
	j_ws(p);
	if (**p == '{' || **p == '[')
	{
		bool obj = (**p == '{');
		jv *last = NULL;
		v = jv_new(obj ? JV_OBJ : JV_ARR);
		if (!v) return NULL;
		(*p)++;
		while (1)
		{
			char *key = NULL;
			jv *item;
			j_ws(p);
			if (**p == (obj ? '}' : ']')) { (*p)++; break; }
			if (obj)
			{
				key = j_string(p);
				if (!key) return NULL;
				j_ws(p);
				if (**p != ':') return NULL;
				(*p)++;
			}
			item = j_value(p);
			if (!item) return NULL;
			item->key = key;
			if (last) last->next = item; else v->child = item;
			last = item;
			j_ws(p);
			if (**p == ',') { (*p)++; continue; }
			if (**p == (obj ? '}' : ']')) { (*p)++; break; }
			return NULL;
		}
		return v;
	}
	if (**p == '"')
	{
		v = jv_new(JV_STR);
		if (!v) return NULL;
		v->s = j_string(p);
		return v;
	}
	if (!strncmp(*p, "true", 4)) { v = jv_new(JV_BOOL); if (v) v->n = 1; (*p) += 4; return v; }
	if (!strncmp(*p, "false", 5)) { v = jv_new(JV_BOOL); (*p) += 5; return v; }
	if (!strncmp(*p, "null", 4)) { v = jv_new(JV_NULL); (*p) += 4; return v; }
	if (**p == '-' || isdigit((unsigned char)**p))
	{
		char *end;
		v = jv_new(JV_NUM);
		if (!v) return NULL;
		v->n = strtod(*p, &end);
		*p = end;
		return v;
	}
	return NULL;
}

static jv *json_parse(cptr text)
{
	jpool_n = 0;
	jstr_n = 0;
	return j_value(&text);
}

static jv *jget(jv *o, cptr key)
{
	jv *c;
	if (!o || o->type != JV_OBJ) return NULL;
	for (c = o->child; c; c = c->next) if (c->key && streq(c->key, key)) return c;
	return NULL;
}
static cptr jstr_of(jv *v) { return (v && v->type == JV_STR) ? v->s : NULL; }
static int jint_of(jv *v, int def) { return (v && v->type == JV_NUM) ? (int)v->n : def; }


/*** Character values (the server's sidebar "indicators", by name) ***/

/* Value 'sub' of indicator 'mark' (e.g. "hp" 0 = current, 1 = maximum) */
static s32b ind_val(cptr mark, int sub)
{
	int i;
	for (i = 0; i < known_indicators; i++)
	{
		indicator_type *i_ptr = &indicators[i];
		if (!i_ptr->pkt || !i_ptr->mark || !streq(i_ptr->mark, mark)) continue;
		if (sub >= i_ptr->amnt) return 0;
		return coffers[coffer_refs[i] + sub];
	}
	return 0;
}
#define IND_CHP ((int)ind_val("hp", 0))
#define IND_MHP ((int)ind_val("hp", 1))
#define IND_CSP ((int)ind_val("sp", 0))
#define IND_MSP ((int)ind_val("sp", 1))


/*** The map (the main map stream: what the client knows of the level) ***/

static int map_w(void) { return p_ptr->stream_wid[0]; }
static int map_h(void) { return p_ptr->stream_hgt[0]; }

static char map_ch(int x, int y)
{
	if (x < 0 || y < 0 || x >= map_w() || y >= map_h()) return ' ';
	return stream_cave(0, y)[x].c;
}

/* Where '@' is on the map (FALSE if not shown) */
static bool map_find_player(int *px, int *py)
{
	int x, y;
	for (y = 0; y < map_h(); y++)
		for (x = 0; x < map_w(); x++)
			if (map_ch(x, y) == '@') { *px = x; *py = y; return TRUE; }
	return FALSE;
}

static bool is_monster_ch(char c) { return isalpha((unsigned char)c) || c == '&'; }
static bool is_item_ch(char c) { return c && strchr("!?=\"|/\\([])}{_-~$,", c) != NULL; }
static bool is_door_ch(char c) { return c == '+'; }

/* Can you walk there (doors count: walking into one opens it) */
static bool is_walkable_ch(char c)
{
	if (c == '.' || c == '\'' || c == '<' || c == '>' || c == '+') return TRUE;
	if (isdigit((unsigned char)c)) return TRUE;	/* Shop entrances */
	if (is_item_ch(c)) return TRUE;
	return FALSE;
}

/* Keypad direction for a step (dx, dy) */
static int dir_of(int dx, int dy)
{
	static const int dirs[3][3] = { { 7, 8, 9 }, { 4, 5, 6 }, { 1, 2, 3 } };
	return dirs[dy + 1][dx + 1];
}

#define AGENT_MAXW 200
#define AGENT_MAXH 70
static short bfs_from[AGENT_MAXH][AGENT_MAXW];	/* Direction index we came from, -1 unseen */
static short bfs_dist[AGENT_MAXH][AGENT_MAXW];

/* Blocked spots (a door that won't open, a step that goes nowhere) */
static int blocked_x[16], blocked_y[16], blocked_n;
static bool is_blocked(int x, int y)
{
	int i;
	for (i = 0; i < blocked_n; i++) if (blocked_x[i] == x && blocked_y[i] == y) return TRUE;
	return FALSE;
}
static void add_blocked(int x, int y)
{
	if (blocked_n < 16) { blocked_x[blocked_n] = x; blocked_y[blocked_n] = y; blocked_n++; }
	else { memmove(blocked_x, blocked_x + 1, sizeof(int) * 15); memmove(blocked_y, blocked_y + 1, sizeof(int) * 15);
		blocked_x[15] = x; blocked_y[15] = y; }
}

typedef bool (*map_test)(int x, int y);

/*
 * Breadth-first from the player to the nearest spot passing 'goal'. Goal
 * spots needn't be walkable (a monster, an unknown edge). Gives the first
 * step's direction and the goal; FALSE if none can be reached.
 */
static bool map_path(int px, int py, map_test goal, int *step_dir, int *gx, int *gy, int *dist)
{
	static int qx[AGENT_MAXW * AGENT_MAXH], qy[AGENT_MAXW * AGENT_MAXH];
	int head = 0, tail = 0, w = MIN(map_w(), AGENT_MAXW), h = MIN(map_h(), AGENT_MAXH);
	int x, y, d;

	for (y = 0; y < h; y++) for (x = 0; x < w; x++) { bfs_from[y][x] = -1; bfs_dist[y][x] = -1; }
	bfs_dist[py][px] = 0;
	qx[tail] = px; qy[tail] = py; tail++;

	while (head < tail)
	{
		int cx = qx[head], cy = qy[head];
		head++;
		if ((cx != px || cy != py) && goal(cx, cy))
		{
			/* Walk back to the first step */
			int sx = cx, sy = cy;
			*gx = cx; *gy = cy; *dist = bfs_dist[cy][cx];
			while (1)
			{
				int k = bfs_from[sy][sx];
				int bx = sx - ((k % 3) - 1), by = sy - ((k / 3) - 1);
				if (bx == px && by == py) { *step_dir = dir_of(sx - px, sy - py); return TRUE; }
				sx = bx; sy = by;
			}
		}
		/* Only walk on through walkable spots */
		if ((cx != px || cy != py) && !is_walkable_ch(map_ch(cx, cy))) continue;
		for (d = 0; d < 9; d++)
		{
			int nx = cx + (d % 3) - 1, ny = cy + (d / 3) - 1;
			if (d == 4) continue;
			if (nx < 0 || ny < 0 || nx >= w || ny >= h) continue;
			if (bfs_dist[ny][nx] >= 0) continue;
			if (is_blocked(nx, ny)) continue;
			if (!is_walkable_ch(map_ch(nx, ny)) && !goal(nx, ny)) continue;
			bfs_dist[ny][nx] = bfs_dist[cy][cx] + 1;
			bfs_from[ny][nx] = d;
			qx[tail] = nx; qy[tail] = ny; tail++;
		}
	}
	return FALSE;
}

/* Goals */
static bool goal_frontier(int x, int y)
{
	int d;
	if (!is_walkable_ch(map_ch(x, y)) || is_door_ch(map_ch(x, y))) return FALSE;
	/* Next to the unknown, or the edge of the shown map (it scrolls) */
	if (x == 0 || y == 0 || x == map_w() - 1 || y == map_h() - 1) return TRUE;
	for (d = 0; d < 9; d++)
		if (map_ch(x + (d % 3) - 1, y + (d / 3) - 1) == ' ') return TRUE;
	return FALSE;
}
static bool goal_door(int x, int y) { return is_door_ch(map_ch(x, y)); }
static bool goal_item(int x, int y) { return is_item_ch(map_ch(x, y)); }
static bool goal_monster(int x, int y) { return is_monster_ch(map_ch(x, y)); }
static bool goal_down(int x, int y) { return map_ch(x, y) == '>'; }
static bool goal_up(int x, int y) { return map_ch(x, y) == '<'; }

/* The nearest monster in view: its glyph and offset (FALSE if none) */
static bool map_nearest_monster(int px, int py, char *c, int *dx, int *dy)
{
	int x, y, best = 9999;
	for (y = 0; y < map_h(); y++)
		for (x = 0; x < map_w(); x++)
		{
			int d;
			if ((x == px && y == py) || !is_monster_ch(map_ch(x, y))) continue;
			d = MAX(ABS(x - px), ABS(y - py));
			if (d < best) { best = d; *c = map_ch(x, y); *dx = x - px; *dy = y - py; }
		}
	return (best < 9999);
}


/*** Keys ***/

static void agent_key(int k) { Term_keypress(k); }
static void agent_keys(cptr s) { while (*s) agent_key((unsigned char)*s++); }

/* "\e" Escape, "\r" Enter, "^X" Ctrl-X, "\\" backslash */
static int agent_send_keys(cptr s)
{
	int n = 0;
	while (*s)
	{
		int k = (unsigned char)*s++;
		if (k == '\\' && *s)
		{
			char c = *s++;
			if (c == 'e') k = ESCAPE;
			else if (c == 'r' || c == 'n') k = '\r';
			else if (c == 't') k = '\t';
			else k = c;
		}
		else if (k == '^' && *s && *s != '^')
		{
			k = KTRL(toupper((unsigned char)*s));
			s++;
		}
		else if (k == '^' && *s == '^') s++;
		agent_key(k);
		n++;
	}
	return n;
}


/*** Modes ***/

#define MODE_IDLE 0
#define MODE_REST 1
#define MODE_EXPLORE 2
#define MODE_COLLECT 3
#define MODE_HUNT 4
#define MODE_DESCEND 5
#define MODE_FLEE 6
#define MODE_MAX 7

static cptr mode_names[MODE_MAX] = { "idle", "rest", "explore", "collect", "hunt", "descend", "flee" };
static cptr mode_descs[MODE_MAX] =
{
	"Do nothing; the player (or send_keys) is in control.",
	"Rest until HP and SP are full or something disturbs you.",
	"Walk to the nearest unexplored floor, opening doors and picking up items on the way; stops when a monster is in view.",
	"Walk to visible items and pick them up.",
	"Attack the nearest visible monster: walk up and fight, or use params.keys (e.g. \"maa'\" to cast) when it is further away.",
	"Find a down staircase on the map and take it (explores to find one).",
	"Read Phase Door if you have it, then head for the up staircase and take it.",
};

static int agent_mode = MODE_IDLE;
static char mode_detail[200] = "";
static u32b mode_since = 0;
static int mode_flee_hp = 50;
static char mode_attack_keys[64] = "";
static u32b next_step = 0;
static int last_px = -1, last_py = -1, same_spot = 0;
static int pending_action = 0;	/* Key to press once we've stepped onto the goal */
static bool flee_phased = FALSE;
static bool last_was_move = FALSE;	/* Wait for the map to show a step */
static int step_x = -1, step_y = -1, step_tries = 0;	/* Where the last step went */

/* A line in the message log, without a -more- prompt (which would stop
 * the client until a key is pressed: fatal for an unattended client) */
static void agent_note(cptr msg)
{
	c_message_add(msg, MSG_LOCAL);
	p_ptr->window |= (PW_MESSAGE);
}

static void mode_set(int mode, cptr detail_in)
{
	char detail[200];

	/* (Copy it: callers pass format(), which the message below reuses) */
	my_strcpy(detail, detail_in ? detail_in : "", sizeof(detail));
	if (agent_mode != mode)
	{
		agent_mode = mode;
		mode_since = agent_ms();
		pending_action = 0;
		same_spot = 0;
		blocked_n = 0;
		flee_phased = FALSE;
		agent_note(format("[Agent] %s%s%s", mode_names[mode], detail[0] ? ": " : "", detail));
	}
	my_strcpy(mode_detail, detail, sizeof(mode_detail));
}

/* Is the client waiting for a command (not in a prompt or menu)? */
static bool agent_ready(void)
{
	if (!agent_at_command || screen_icky) return FALSE;
	if (Term->key_head != Term->key_tail) return FALSE;
	return TRUE;
}

static int inven_find(cptr name)
{
	int i;
	for (i = 0; i < INVEN_PACK; i++)
		if (inventory[i].tval && inventory_name[i] && my_stristr(inventory_name[i], name)) return i;
	return -1;
}

/* Take one step towards 'goal'; FALSE if there's no way */
static bool mode_step_to(int px, int py, map_test goal, int action)
{
	int dir, gx, gy, dist;
	if (!map_path(px, py, goal, &dir, &gx, &gy, &dist)) return FALSE;

	/* A door next to you: open it */
	if (dist == 1 && is_door_ch(map_ch(gx, gy)) && goal == goal_door)
	{
		agent_keys(format("o%d", dir));
		return TRUE;
	}
	/* The next step is a door: open it first */
	{
		int sx = px + ((dir - 1) % 3) - 1, sy = py + 1 - ((dir - 1) / 3);
		if (is_door_ch(map_ch(sx, sy)))
		{
			agent_keys(format("o%d", dir));
			return TRUE;
		}
	}
	{
		int sx = px + ((dir - 1) % 3) - 1, sy = py + 1 - ((dir - 1) / 3);
		if (sx == step_x && sy == step_y) step_tries++;
		else { step_x = sx; step_y = sy; step_tries = 0; }
		/* Tried this step too often without getting anywhere: avoid it */
		if (step_tries >= 8) { add_blocked(sx, sy); step_tries = 0; }
	}
	agent_keys(format(";%d", dir));
	last_was_move = TRUE;
	if (dist == 1 && action) pending_action = action;
	return TRUE;
}

static void agent_mode_tick(void)
{
	int px, py;
	u32b now = agent_ms();
	char mc;
	int mdx, mdy;

	if (agent_mode == MODE_IDLE) return;
	if ((s32b)(now - next_step) < 0) return;
	if (!agent_ready()) return;
	if (!map_find_player(&px, &py)) return;

	/* Danger: stop (except when resting or fleeing) */
	if (agent_mode != MODE_REST && agent_mode != MODE_FLEE && IND_MHP > 0 &&
	    IND_CHP * 100 < IND_MHP * mode_flee_hp)
	{
		mode_set(MODE_IDLE, format("stopped: HP %d/%d is below %d%%", IND_CHP, IND_MHP, mode_flee_hp));
		return;
	}

	/* After a step, wait for the map to show it (or give up after a while) */
	if (last_was_move && px == last_px && py == last_py)
	{
		if (++same_spot < 4) { next_step = now + 120; return; }
	}
	same_spot = 0;
	last_was_move = FALSE;
	last_px = px; last_py = py;
	next_step = now + 150;

	/* Stepped onto the goal: do what we came for */
	if (pending_action)
	{
		agent_key(pending_action);
		pending_action = 0;
		next_step = now + 300;
		return;
	}

	switch (agent_mode)
	{
		case MODE_REST:
			if (IND_CHP >= IND_MHP && IND_CSP >= IND_MSP)
			{
				mode_set(MODE_IDLE, "rested: HP and SP full");
				return;
			}
			if (map_nearest_monster(px, py, &mc, &mdx, &mdy))
			{
				mode_set(MODE_IDLE, format("can't rest: monster '%c' in view at %+d,%+d", mc, mdx, mdy));
				return;
			}
			agent_key('R');
			next_step = now + 3000;
			return;

		case MODE_EXPLORE:
			if (map_nearest_monster(px, py, &mc, &mdx, &mdy))
			{
				mode_set(MODE_IDLE, format("monster '%c' in view at %+d,%+d", mc, mdx, mdy));
				return;
			}
			if (mode_step_to(px, py, goal_item, 'g')) return;
			if (mode_step_to(px, py, goal_frontier, 0)) return;
			if (mode_step_to(px, py, goal_door, 0)) return;
			mode_set(MODE_IDLE, "explored all I can reach");
			return;

		case MODE_COLLECT:
			if (!mode_step_to(px, py, goal_item, 'g')) mode_set(MODE_IDLE, "no more items in view");
			return;

		case MODE_HUNT:
			if (!map_nearest_monster(px, py, &mc, &mdx, &mdy))
			{
				mode_set(MODE_IDLE, "no monster in view");
				return;
			}
			if (MAX(ABS(mdx), ABS(mdy)) > 1 && mode_attack_keys[0])
			{
				agent_send_keys(mode_attack_keys);
				next_step = now + 600;
				return;
			}
			if (MAX(ABS(mdx), ABS(mdy)) == 1)
			{
				agent_keys(format(";%d", dir_of(mdx, mdy)));
				next_step = now + 250;
				return;
			}
			if (!mode_step_to(px, py, goal_monster, 0)) mode_set(MODE_IDLE, format("can't reach monster '%c'", mc));
			return;

		case MODE_DESCEND:
			if (map_nearest_monster(px, py, &mc, &mdx, &mdy) && MAX(ABS(mdx), ABS(mdy)) <= 2)
			{
				mode_set(MODE_IDLE, format("monster '%c' next to you at %+d,%+d", mc, mdx, mdy));
				return;
			}
			if (mode_step_to(px, py, goal_down, '>')) return;
			if (mode_step_to(px, py, goal_frontier, 0)) return;
			if (mode_step_to(px, py, goal_door, 0)) return;
			mode_set(MODE_IDLE, "no way down found");
			return;

		case MODE_FLEE:
		{
			int slot;
			if (!flee_phased && (slot = inven_find("Phase Door")) >= 0 && my_stristr(inventory_name[slot], "Scroll"))
			{
				agent_keys(format("r%c", I2A(slot)));
				flee_phased = TRUE;
				next_step = now + 500;
				return;
			}
			flee_phased = TRUE;
			if (mode_step_to(px, py, goal_up, '<')) return;
			mode_set(MODE_IDLE, "fled; no up staircase in view");
			return;
		}
	}
}


/*** Tools ***/

static void tool_state(sbuf *r)
{
	char name[80], cls[80];
	my_strcpy(name, p_name + race_info[race].name, sizeof(name));
	my_strcpy(cls, c_name + c_info[pclass].name, sizeof(cls));
	sb_add(r, "{\"name\":"); sb_json_str(r, nick);
	sb_add(r, ",\"race\":"); sb_json_str(r, name);
	sb_add(r, ",\"class\":"); sb_json_str(r, cls);
	sb_addf(r, ",\"level\":%d,\"exp\":%ld,\"hp\":%d,\"mhp\":%d,\"sp\":%d,\"msp\":%d,\"depth\":%d,\"gold\":%ld,\"speed\":%d",
		ind_val("level", 0), (long)ind_val("exp", 0), IND_CHP, IND_MHP, IND_CSP, IND_MSP,
		ind_val("depth", 0), (long)ind_val("gold", 0), (int)ind_val("speed", 0));
	sb_add(r, ",\"status\":[],\"mode\":"); sb_json_str(r, mode_names[agent_mode]);
	sb_add(r, ",\"mode_detail\":"); sb_json_str(r, mode_detail);
	sb_add(r, "}");
}

static void tool_screen(sbuf *r)
{
	int x, y, w, h;
	term *t = ang_term[0];
	if (!t) return;
	w = t->wid; h = t->hgt;
	for (y = 0; y < h; y++)
	{
		char line[256];
		int n = 0;
		for (x = 0; x < w && x < 255; x++)
		{
			char c = t->scr->c[y][x];
			line[n++] = (c >= 32 && c < 127) ? c : ' ';
		}
		while (n > 0 && line[n - 1] == ' ') n--;
		line[n] = '\0';
		sb_add(r, line);
		sb_add(r, "\n");
	}
}

static void tool_messages(sbuf *r, int count)
{
	int i, n = message_num();
	if (count <= 0 || count > 200) count = 20;
	if (count > n) count = n;
	sb_add(r, "{\"messages\":[");
	for (i = count - 1; i >= 0; i--)
	{
		sb_json_str(r, message_str(i));
		if (i) sb_add(r, ",");
	}
	sb_add(r, "]}");
}

static void tool_items(sbuf *r, bool equip)
{
	int i, first = 1;
	sb_add(r, "{\"items\":[");
	for (i = equip ? INVEN_WIELD : 0; i < (equip ? INVEN_TOTAL : INVEN_PACK); i++)
	{
		if (!inventory[i].tval) continue;
		if (!first) sb_add(r, ",");
		first = 0;
		sb_addf(r, "{\"slot\":%d", i);
		if (!equip) sb_addf(r, ",\"letter\":\"%c\",\"count\":%d", I2A(i), inventory[i].number);
		sb_add(r, ",\"name\":");
		sb_json_str(r, inventory_name[i] ? inventory_name[i] : "");
		sb_add(r, "}");
	}
	sb_add(r, "]}");
}

static void tool_map(sbuf *r, int radius)
{
	int px = 0, py = 0, x, y;
	bool found = map_find_player(&px, &py);
	if (radius <= 0 || radius > 40) radius = 10;
	if (!found) { sb_add(r, "(the map isn't shown)\n"); return; }
	for (y = py - radius; y <= py + radius; y++)
	{
		char line[100];
		int n = 0;
		for (x = px - radius * 2; x <= px + radius * 2 && n < 98; x++)
		{
			char c = map_ch(x, y);
			line[n++] = (c >= 32 && c < 127) ? c : ' ';
		}
		line[n] = '\0';
		sb_add(r, line);
		sb_add(r, "\n");
	}
	sb_addf(r, "(you are the @ in the middle; map position %d,%d)\n", px, py);
}

static void tool_modes(sbuf *r)
{
	int i;
	sb_add(r, "{\"modes\":[");
	for (i = 0; i < MODE_MAX; i++)
	{
		if (i) sb_add(r, ",");
		sb_add(r, "{\"name\":"); sb_json_str(r, mode_names[i]);
		sb_add(r, ",\"description\":"); sb_json_str(r, mode_descs[i]);
		sb_add(r, ",\"params\":{\"flee_hp\":\"percent of HP that stops the mode (default 50)\"");
		if (i == MODE_HUNT) sb_add(r, ",\"keys\":\"keys to attack from range, e.g. maa' (send_keys syntax)\"");
		sb_add(r, "}}");
	}
	sb_add(r, "]}");
}

/* tools/call: the text result; FALSE for an error */
static bool tool_call(cptr name, jv *args, sbuf *r)
{
	if (streq(name, "get_state")) tool_state(r);
	else if (streq(name, "get_screen")) tool_screen(r);
	else if (streq(name, "get_messages")) tool_messages(r, jint_of(jget(args, "count"), 20));
	else if (streq(name, "get_inventory")) tool_items(r, FALSE);
	else if (streq(name, "get_equipment")) tool_items(r, TRUE);
	else if (streq(name, "get_map")) tool_map(r, jint_of(jget(args, "radius"), 10));
	else if (streq(name, "list_modes")) tool_modes(r);
	else if (streq(name, "get_mode"))
	{
		sb_add(r, "{\"mode\":"); sb_json_str(r, mode_names[agent_mode]);
		sb_add(r, ",\"detail\":"); sb_json_str(r, mode_detail);
		{
			int px = -1, py = -1;
			bool seen = map_find_player(&px, &py);
			sb_addf(r, ",\"since_ms\":%lu,\"where\":\"%s\",\"netloops\":%ld,\"polls\":%ld,\"ready\":%s,\"waiting_for_command\":%s,\"screen_busy\":%s,\"keys_queued\":%s,\"player_on_map\":%s,\"map\":\"%dx%d\"}",
				(unsigned long)(agent_ms() - mode_since), agent_where, agent_netloops, agent_polls, agent_ready() ? "true" : "false",
				agent_at_command ? "true" : "false", screen_icky ? "true" : "false",
				(Term->key_head != Term->key_tail) ? "true" : "false", seen ? "true" : "false",
				map_w(), map_h());
		}
	}
	else if (streq(name, "send_keys"))
	{
		cptr keys = jstr_of(jget(args, "keys"));
		if (!keys) { sb_add(r, "send_keys needs \"keys\""); return FALSE; }
		sb_addf(r, "{\"sent\":%d}", agent_send_keys(keys));
	}
	else if (streq(name, "chat"))
	{
		char line[80];
		cptr text = jstr_of(jget(args, "text"));
		if (!text || !text[0]) { sb_add(r, "chat needs \"text\""); return FALSE; }
		my_strcpy(line, text, sizeof(line));
		send_msg(line);
		sb_add(r, "{\"sent\":true}");
	}
	else if (streq(name, "set_mode"))
	{
		cptr m = jstr_of(jget(args, "mode"));
		jv *params = jget(args, "params");
		int i;
		if (!m) { sb_add(r, "set_mode needs \"mode\""); return FALSE; }
		for (i = 0; i < MODE_MAX; i++) if (streq(m, mode_names[i])) break;
		if (i == MODE_MAX) { sb_addf(r, "no mode \"%s\" (see list_modes)", m); return FALSE; }
		mode_flee_hp = jint_of(jget(params, "flee_hp"), 50);
		my_strcpy(mode_attack_keys, jstr_of(jget(params, "keys")) ? jstr_of(jget(params, "keys")) : "", sizeof(mode_attack_keys));
		agent_mode = MODE_IDLE;	/* (so mode_set announces it) */
		mode_set(i, "");
		next_step = 0;
		sb_add(r, "{\"mode\":"); sb_json_str(r, mode_names[i]); sb_add(r, "}");
	}
	else { sb_addf(r, "unknown tool \"%s\"", name); return FALSE; }
	return TRUE;
}

static void tools_list(sbuf *r)
{
	static const char *tools[][3] =
	{
		{ "get_state", "Character: level, HP/SP, depth, gold, speed, and the autopilot mode.", "{}" },
		{ "get_screen", "The client's main screen as text (map, sidebar, messages).", "{}" },
		{ "get_messages", "Recent game messages, newest last.", "{\"count\":{\"type\":\"integer\"}}" },
		{ "get_inventory", "Items in the pack: slot letter, name, count.", "{}" },
		{ "get_equipment", "Items worn and wielded.", "{}" },
		{ "get_map", "Map around the character (@ in the middle).", "{\"radius\":{\"type\":\"integer\"}}" },
		{ "send_keys", "Type keys into the client. \\e Escape, \\r Enter, ^X Ctrl-X.", "{\"keys\":{\"type\":\"string\"}}" },
		{ "chat", "Say something in the game's chat (as the player).", "{\"text\":{\"type\":\"string\"}}" },
		{ "list_modes", "Autopilot modes the client can play by itself.", "{}" },
		{ "set_mode", "Switch the autopilot mode (idle, rest, explore, collect, hunt, descend, flee).", "{\"mode\":{\"type\":\"string\"},\"params\":{\"type\":\"object\"}}" },
		{ "get_mode", "The current mode, why it stopped, and for how long it has run.", "{}" },
	};
	int i, n = sizeof(tools) / sizeof(tools[0]);
	sb_add(r, "{\"tools\":[");
	for (i = 0; i < n; i++)
	{
		if (i) sb_add(r, ",");
		sb_add(r, "{\"name\":"); sb_json_str(r, tools[i][0]);
		sb_add(r, ",\"description\":"); sb_json_str(r, tools[i][1]);
		sb_addf(r, ",\"inputSchema\":{\"type\":\"object\",\"properties\":%s}}", tools[i][2]);
	}
	sb_add(r, "]}");
}

/* One JSON-RPC message; the reply body (empty for a notification) */
static void agent_rpc(cptr body, sbuf *out)
{
	jv *req = json_parse(body), *id, *params;
	cptr method;
	char idbuf[64] = "null";

	if (!req) { sb_add(out, "{\"jsonrpc\":\"2.0\",\"id\":null,\"error\":{\"code\":-32700,\"message\":\"Parse error\"}}"); return; }
	method = jstr_of(jget(req, "method"));
	id = jget(req, "id");
	params = jget(req, "params");
	if (!id) return;	/* Notification */
	if (id->type == JV_NUM) strnfmt(idbuf, sizeof(idbuf), "%ld", (long)id->n);
	else if (id->type == JV_STR) { sbuf t; sb_init(&t); sb_json_str(&t, id->s); my_strcpy(idbuf, t.s, sizeof(idbuf)); sb_free(&t); }

	sb_addf(out, "{\"jsonrpc\":\"2.0\",\"id\":%s,", idbuf);
	if (!method) sb_add(out, "\"error\":{\"code\":-32600,\"message\":\"Invalid request\"}}");
	else if (streq(method, "initialize"))
		sb_addf(out, "\"result\":{\"protocolVersion\":\"2025-03-26\",\"capabilities\":{\"tools\":{}},"
			"\"serverInfo\":{\"name\":\"mangband-client\",\"version\":\"2.1.%d\"},"
			"\"instructions\":\"You are steering a MAngband character. Read get_state and get_map, then pick an autopilot mode with set_mode; the client plays it by itself until it stops (see mode_detail). Use send_keys for anything else.\"}}",
			MANGBAND_BUILD);
	else if (streq(method, "ping")) sb_add(out, "\"result\":{}}");
	else if (streq(method, "tools/list")) { sb_add(out, "\"result\":"); tools_list(out); sb_add(out, "}"); }
	else if (streq(method, "tools/call"))
	{
		sbuf text;
		bool ok;
		cptr name = jstr_of(jget(params, "name"));
		sb_init(&text);
		ok = name ? tool_call(name, jget(params, "arguments"), &text) : (sb_add(&text, "missing tool name"), FALSE);
		sb_add(out, "\"result\":{\"content\":[{\"type\":\"text\",\"text\":");
		sb_json_str(out, text.s);
		sb_addf(out, "}],\"isError\":%s}}", ok ? "false" : "true");
		sb_free(&text);
	}
	else sb_addf(out, "\"error\":{\"code\":-32601,\"message\":\"Method not found\"}}");
}


/*** HTTP ***/

/* The value of header 'name' in a request (copied into buf) */
static bool http_header(cptr req, cptr name, char *buf, int len)
{
	cptr p = req;
	int n = strlen(name);
	while ((p = strchr(p, '\n')) != NULL)
	{
		p++;
		if (!my_strnicmp(p, name, n) && p[n] == ':')
		{
			int i = 0;
			p += n + 1;
			while (*p == ' ') p++;
			while (*p && *p != '\r' && *p != '\n' && i < len - 1) buf[i++] = *p++;
			buf[i] = '\0';
			return TRUE;
		}
	}
	return FALSE;
}

/* Is a Host or Origin value this PC? */
static bool http_local(cptr v)
{
	if (!strncmp(v, "http://", 7)) v += 7;
	return (!strncmp(v, "127.0.0.1", 9) || !my_strnicmp(v, "localhost", 9)) &&
		(v[9] == '\0' || v[9] == ':' || v[9] == '/');
}

static void conn_reply(agent_conn *c, cptr status, cptr type, cptr body)
{
	sbuf b;
	sb_init(&b);
	sb_addf(&b, "HTTP/1.1 %s\r\nContent-Type: %s\r\nContent-Length: %d\r\nConnection: close\r\n\r\n",
		status, type, (int)strlen(body));
	sb_add(&b, body);
	c->out = b.s;
	c->out_len = b.len;
	c->out_pos = 0;
}

static void conn_close(agent_conn *c)
{
	if (c->fd != AGENT_BADSOCK) closesocket(c->fd);
	c->fd = AGENT_BADSOCK;
	if (c->out) free(c->out);
	c->out = NULL;
	c->in_len = c->out_len = c->out_pos = 0;
}

/* A whole request is in: answer it */
static void conn_handle(agent_conn *c, char *req, cptr body)
{
	char host[128] = "", origin[256] = "";

	http_header(req, "Host", host, sizeof(host));
	if (!http_local(host) || (http_header(req, "Origin", origin, sizeof(origin)) && !http_local(origin)))
	{
		conn_reply(c, "403 Forbidden", "text/plain", "Only this PC may talk to the MAngband agent bridge.\n");
		return;
	}
	if (!strncmp(req, "POST /mcp ", 10))
	{
		sbuf out;
		sb_init(&out);
		agent_rpc(body, &out);
		if (out.len) conn_reply(c, "200 OK", "application/json", out.s);
		else conn_reply(c, "202 Accepted", "text/plain", "");
		sb_free(&out);
		return;
	}
	if (!strncmp(req, "GET /mcp ", 9))
	{
		conn_reply(c, "405 Method Not Allowed", "text/plain", "Use POST.\n");
		return;
	}
	conn_reply(c, "404 Not Found", "text/plain", "MAngband agent bridge: POST /mcp\n");
}

static void conn_poll(agent_conn *c)
{
	int n;
	char *hdr_end;

	if (c->fd == AGENT_BADSOCK) return;

	/* Sending the reply */
	if (c->out)
	{
		n = send(c->fd, c->out + c->out_pos, c->out_len - c->out_pos, 0);
		if (n > 0) c->out_pos += n;
		else if (n < 0 && AGENT_WOULDBLOCK(agent_sockerr)) return;
		if (n <= 0 || c->out_pos >= c->out_len) conn_close(c);
		return;
	}

	/* Reading the request */
	n = recv(c->fd, c->in + c->in_len, AGENT_BUF - 1 - c->in_len, 0);
	if (n == 0 || (n < 0 && !AGENT_WOULDBLOCK(agent_sockerr))) { conn_close(c); return; }
	if (n > 0) c->in_len += n;
	c->in[c->in_len] = '\0';

	hdr_end = strstr(c->in, "\r\n\r\n");
	if (hdr_end)
	{
		char lenbuf[32] = "0";
		int body_len, have;
		*hdr_end = '\0';
		http_header(c->in, "Content-Length", lenbuf, sizeof(lenbuf));
		body_len = atoi(lenbuf);
		have = c->in_len - (int)(hdr_end + 4 - c->in);
		if (body_len < 0 || body_len > AGENT_BUF - 1024) { conn_reply(c, "413 Payload Too Large", "text/plain", "Too big\n"); return; }
		if (have >= body_len)
		{
			hdr_end[4 + body_len] = '\0';
			conn_handle(c, c->in, hdr_end + 4);
			return;
		}
		*hdr_end = '\r';	/* Not all here yet */
	}
	else if (c->in_len >= AGENT_BUF - 1) conn_reply(c, "431 Request Header Fields Too Large", "text/plain", "Too big\n");
}

static void set_nonblocking(agent_sock fd)
{
#ifdef WINDOWS
	u_long on = 1;
	ioctlsocket(fd, FIONBIO, &on);
#else
	fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
#endif
}


/*** Starting, and the poll ***/

void agent_init(void)
{
	struct sockaddr_in sin;
	int i, on = 1;
	s32b port = AGENT_DEFAULT_PORT;
	bool want = conf_get_int("Agent", "enabled", 0) ? TRUE : FALSE;

	clia_read_bool(&want, "agent");
	port = conf_get_int("Agent", "port", AGENT_DEFAULT_PORT);
	clia_read_int(&port, "agentport");
	if (!want) return;
	agent_port = (int)port;

	for (i = 0; i < AGENT_MAX_CONN; i++) { agent_conns[i].fd = AGENT_BADSOCK; agent_conns[i].out = NULL; }

	agent_listen = socket(AF_INET, SOCK_STREAM, 0);
	if (agent_listen == AGENT_BADSOCK) { plog("Agent bridge: no socket."); return; }
	setsockopt(agent_listen, SOL_SOCKET, SO_REUSEADDR, (const char *)&on, sizeof(on));
	memset(&sin, 0, sizeof(sin));
	sin.sin_family = AF_INET;
	sin.sin_port = htons((u16b)agent_port);
	sin.sin_addr.s_addr = htonl(INADDR_LOOPBACK);	/* 127.0.0.1 only */
	if (bind(agent_listen, (struct sockaddr *)&sin, sizeof(sin)) < 0 || listen(agent_listen, 4) < 0)
	{
		plog(format("Agent bridge: can't listen on 127.0.0.1:%d (in use?).", agent_port));
		closesocket(agent_listen);
		agent_listen = AGENT_BADSOCK;
		return;
	}
	set_nonblocking(agent_listen);
#ifdef WINDOWS
	/* Keep polling even while the client waits for a key */
	SetTimer(NULL, 0, 100, agent_timer);
#endif
	agent_enabled = TRUE;
}

static void agent_poll_aux(void);

/* Called from the network loop, and (Windows) a 100 ms timer: the client
 * sometimes waits for a key without running its network loop (welcome
 * pages, -more- and the like), and the bridge must still answer then */
void agent_poll(void)
{
	static bool busy = FALSE;
	if (!agent_enabled || busy) return;
	busy = TRUE;
	agent_poll_aux();
	busy = FALSE;
}

#ifdef WINDOWS
static VOID CALLBACK agent_timer(HWND hwnd, UINT msg, UINT_PTR id, DWORD time)
{
	agent_poll();
}
#endif

static void agent_poll_aux(void)
{
	int i;
	static bool announced = FALSE;

	agent_polls++;

	if (!announced && agent_at_command)
	{
		agent_note(format("[Agent] MCP bridge on http://127.0.0.1:%d/mcp (this PC only).", agent_port));
		announced = TRUE;
	}

	/* New connections */
	while (1)
	{
		agent_sock fd = accept(agent_listen, NULL, NULL);
		if (fd == AGENT_BADSOCK) break;
		for (i = 0; i < AGENT_MAX_CONN; i++) if (agent_conns[i].fd == AGENT_BADSOCK) break;
		if (i == AGENT_MAX_CONN) { closesocket(fd); continue; }
		set_nonblocking(fd);
		agent_conns[i].fd = fd;
		agent_conns[i].in_len = 0;
	}

	for (i = 0; i < AGENT_MAX_CONN; i++) conn_poll(&agent_conns[i]);

	/* Just logged in by itself (--autologin): the server's welcome page
	 * waits for a key. If the client is held outside the command prompt
	 * for 2 s with nothing queued in its first 30 s on the map, press
	 * Escape (three times at most) */
	if (client_autologin)
	{
		static u32b on_map_at = 0, held_since = 0;
		static int presses = 0;
		u32b now = agent_ms();
		int px, py;

		if (!on_map_at && map_find_player(&px, &py)) on_map_at = now;
		if (on_map_at && presses < 3 && now - on_map_at < 30000 && !agent_at_command &&
		    Term->key_head == Term->key_tail)
		{
			if (!held_since) held_since = now;
			else if (now - held_since > 2000)
			{
				agent_key(ESCAPE);
				presses++;
				held_since = 0;
			}
		}
		else held_since = 0;
	}

	agent_mode_tick();
}
