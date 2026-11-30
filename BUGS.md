# Bug list

Bugs found while playing the `custom-rules` build. Newest at the bottom.

| # | Bug | Status | Fix |
|---|-----|--------|-----|
| 1 | Item menu (Y) offers actions that don't apply to the item | Fixed | The menu passed the command's tval straight into the item-tester table. It now uses `command_tester_okay()`, the same check the game uses elsewhere (`src/client/c-pad.c`). |
| 2 | Item menu has no way to study a spell or prayer | Fixed | Same cause as #1. Study, cast and pray now appear for your own class's books only. |
| 3 | Holding the right stick to dig queues up a long backlog of digs | Fixed | The client sends digs faster than you get turns. The server now keeps at most one dig waiting and drops the extras (`recv_command` in `src/server/net-game.c`). |
