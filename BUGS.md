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
