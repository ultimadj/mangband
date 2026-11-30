# Bug list

Bugs found while playing the `custom-rules` build. Newest at the bottom.

| # | Bug | Status | Fix |
|---|-----|--------|-----|
| 1 | Item menu (Y) offers actions that don't apply to the item | Fixed | The menu passed the command's tval straight into the item-tester table. It now uses `command_tester_okay()`, the same check the game uses elsewhere (`src/client/c-pad.c`). |
| 2 | Item menu has no way to study a spell or prayer | Fixed | Same cause as #1. Study, cast and pray now appear for your own class's books only. |
| 3 | Holding the right stick to dig queues up a long backlog of digs | Fixed | The client sends digs faster than you get turns. The server now keeps at most one dig waiting and drops the extras (`recv_command` in `src/server/net-game.c`). |
| 4 | Item menu needs a quick way to destroy junk (potions etc.) | Done | The game's destroy command (`k`) is listed in the item menu as "Kill (destroy)". It asks how many and to confirm. |
| 5 | Item menu needs Identify | Done | Uses a learned Identify spell or an Identify scroll you carry; no inscription needed. If you have both, a menu lists the spell first. The chosen item is sent along, so there's no second prompt (`pad_identify` in `src/client/c-pad.c`). |
| 6 | No controller shortcut for "max" in a quantity prompt | Done | Y in a quantity prompt enters the maximum and confirms it. |
| 7 | Long lists are slow to scroll with the D-pad | Done | In any list, the right stick points at a spot in it by angle, clockwise from the top: up = first, right = 25%, down = 50%, left = 75%. Rolling it sweeps the highlight; then fine-tune with the D-pad (`pad_list_jump` in `src/client/c-pad.c`). |
| 8 | Item menu lists actions in an arbitrary order | Done | The main use comes first (cast/pray, quaff, read, eat, aim, use, zap, activate, fire, wield, take off), then Study, then other actions and Identify, with Inspect, Inscribe, Drop and Kill last (`pad_action_rank` in `src/client/c-pad.c`). |
| 9 | Right-stick list jump never fired | Fixed | On the first push the movement check worked out to zero, so the jump was skipped. The first push now always jumps (`pad_list_jump` in `src/client/c-pad.c`). |
| 10 | Picking spells with the controller is slow | Done | Hot lists. Hold RT (attack spells), RB (utility spells), D-pad right (food) or D-pad left (potions) to show a list: the entry last used from it, then up to 6 pinned entries (the last one can appear twice). Point the right stick (or use the D-pad/left stick) and let go, or press A, to use one. A quick tap uses the most recent entry right away (or opens the browser if there is none). Hold + X, or the list's last row, opens the full browser; Y there pins or unpins (pinned spells get a green `+`). Y on a list row also pins/unpins. Spells cast from a list aim at the closest monster. Pins are saved per character in the client's config file (`[Hotlist-<name>]`) (`/*** Hot lists ***/` in `src/client/c-pad.c`). |
| 11 | Reading scroll quick-slot 1 moved | Changed | D-pad right is now the food list, so `r1` moved to LB + D-pad right (it was "eat", which the food list replaces). D-pad left (`q1`) is now the potion list. Set `hot_lists = 0` in `[Controller]` for the old layout. |
| 12 | Version bump | Done | Client and server are 2.1, shown as 2.1.<build> (`MANGBAND_BUILD` in `src/common/defines.h`). The protocol and the `V:` lines in `lib/edit/*.txt` use 2.1.0. |
| 13 | Server version check treated newer clients as old | Fixed | `client_version_atleast` compared major, minor and patch separately, so 2.1.0 counted as older than 1.5.3. It now compares them in order (`src/server/net-server.c`). |
| 14 | Server must not appear on the public server list | Done | The metaserver code is compiled out unless `ALLOW_METASERVER` is defined (`src/server/mdefines.h`): no DNS lookup, no reports, and `REPORT_TO_METASERVER = true` is ignored with a log line. |
| 15 | Server ignored `-c<file>` (choose a config file) | Fixed | The option was read but the file was never opened, so the server always quit with "cannot open file" (`load_server_cfg` in `src/server/init2.c`). |
| 16 | No automated tests | Done | `tests/` has a test suite: unit tests for the version check and the controller layer (hot lists, plus the earlier fixes above), and a server smoke test. Run `tests\run-tests.ps1`; see `tests/README.md`. |
