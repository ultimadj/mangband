# Tests

These tests describe how the game is meant to behave. Each test is named after
one behaviour, such as `tap_rt_uses_most_recent_attack_spell` or
`release_after_list_closed_does_nothing`. When a test fails, its name says
which promise was broken.

## Running

From the `mangband` folder:

```
powershell -ExecutionPolicy Bypass -File tests\run-tests.ps1           # everything
powershell -ExecutionPolicy Bypass -File tests\run-tests.ps1 -NoSmoke  # unit tests only
```

You need the Visual Studio C build tools; the script finds them with
`vswhere`. The smoke test runs the real `mangband.exe`, so build the server
first. Build output goes to `tests\build\`.

## What's covered

| Suite | File | Covers |
|---|---|---|
| version | `unit/test_version.c` | Version 2.1 (shown as 2.1.<build>). The server's client-version check compares versions in order (2.1.0 is newer than 1.5.3), and which clients it accepts. |
| controller | `unit/test_pad.c` | Hot lists: tap and hold timing, hold + X, which button opens which list, LB + D-pad quick-slots, turning lists off, list buttons, what counts as most recent (attack vs utility, items by command), list order (the most recent entry can appear twice), pinning (at most 6), saving per character, finding books and items after they move, greyed-out entries, casting with auto-aim, the food and potion browsers, the scrolls list on LB + D-pad right (#32), the escapes list on D-pad right (escape items only, a tap falling back to Phase Door) and food on LB + D-pad left (#33), row keys in lists and browsers (#27), letter keys in the item menu and Identify picker (#26), pinning from the item menu (#28), rumble (#30), the sidebar summary (#31), the "Mule..." row and mule menu with option menus like "buy which mule" (#36, #40), pins finding books from cut-off saved names (#39), and aimed spells that don't hurt (Stone to Mud...) going to utility and asking for a direction (#43, #44). Also the earlier controller fixes in `BUGS.md`: the item menu (#1, #2, #4, #8), Identify (#5), Y for the maximum quantity (#6), and pointing into lists with the right stick (#7, #9). |
| packet | `unit/test_packet.c` | The server's checks on what clients send (`src/server/packet-check.h`), against its real command table: command ids (#17), every command's scheme has a format (#25), all fields must be read (#18), item numbers in the pack or store (#19), info request kinds (#20), passwords plain or hashed (#21), spell numbers in the book (#23), auto-aim asking for a direction when there is nothing to aim at (#29). `test_packet.exe --ids` prints the command ids the smoke test uses. |
| mule | `unit/test_mule.c` | The pack mule's rules (#34, #35, `src/server/mule-rules.h`): the four kinds (prices, trading up by the difference, what each can do, the assistant heading off when nearly full), travel and town times, ambush odds and outcomes, the best store's offer, the floor price, the auto-loot filter, shopping list matching; the arcane assistant and when it goes by Recall (#49), pickups every 3 seconds and swapping only for something better (#45, #48), "great" as good as what you wear, and supplies paid from takings then the pouch, with the pouch target before your share (#46, #47). |
| scenario: agent-client | `scenario/agent-client.ps1` | The Windows client's agent bridge (#53, #54): off without `--agent`; with it, MCP on 127.0.0.1 answers initialize and lists the tools; refuses a foreign Origin and isn't reachable from the network; reads the character and screen; `chat` reaches the server (a `/test` recall to level 1); `collect` picks up a placed long sword; `explore` walks the level or stops and says why; `set_mode idle` stops it. Runs a copy of the client in `testsbuildgentclient` with its own INI (USERPROFILE too), so the player's settings are untouched. |
| scenario: arcane-assistant | `scenario/arcane-assistant.ps1` | The arcane assistant on a real dungeon level (#45-#49): bought in town for 4,000; at 250 ft with a full pack it drops a pebble for a long sword the character was shown, leaves a dagger it wasn't shown, reads Identify on the sword and hands it over, goes by Word of Recall paid from the pouch, is never ambushed that way (ambushes are certain on foot here) and comes back; with an empty pouch it walks and is ambushed. A second server with shortened trip times checks that Recall skips the road but not its time in town. |
| server-smoke | `smoke/server-smoke.ps1` | The server starts with the 2.1.0 data files, reports version 2.1.0, ignores `REPORT_TO_METASERVER = true`, never reports to the metaserver, and opens no UDP socket. Over the real protocol (`smoke/mang-net.ps1`) it then plays a malicious client: a bad command id (#17), an unknown info request (#20), taking over a logged-in character with the wrong password (#21), a WebSocket frame claiming 4 GB (#22), and, with a new character in the game, help (#25), a spell not in the book (#23), an 80-letter inscription (#18) and an item past the pack (#19). Each time only that client is dropped and the server keeps running. Without the fixes, 9 of these checks fail and the server crashes. Then the pack mule (#34, #35), with trips taking no time: a new character has none and is told the prices; a basic mule costs 100 gold, can't be bought twice, and refuses identifying and auto-loot; an item under the floor price comes back; with floor 1 it sells and the gold arrives on return; the status shows the trip; auto-loot, the pouch and the shopping list take settings; a basic mule won't keep Identify scrolls, keeps rations, buys them on a trip sent just to restock and hands them over, and takes a pouch target (#46, #47); and after the character is saved, the server is restarted and the mule loads back from the save. It runs on port 18396 from a copy of the config with its own empty save folder, and is killed without saving. Run the unit tests first: it gets command ids from `test_packet.exe`. |

## How the unit tests work

`test_pad.c` includes `src/client/c-pad.c` directly, so it can call the
file's static functions. Everything else the controller code uses is
replaced with a small fake at the top of the test file: the key queue, the
config file, the inventory, the spell list, the commands, menus and
messages. Tests drive it the way the platform layer does, by calling
`pad_update()` with buttons and a time in milliseconds, and then check the
keys it sent.

`test.h` holds the whole framework. `CHECK`, `CHECK_INT` and `CHECK_STR`
record a failure and keep going, and `RUN` resets everything between tests.

## Not covered yet

These are tested by hand for now:

- `BUGS.md` #3: the server keeps only one dig waiting (`recv_command` in
  `src/server/net-game.c`).
- Parts of the pack mule (#34) that need luck or a prepared world:
  identifying an unknown item for a fee, buying from the black market,
  an assistant collecting seen items and swapping, handing you items as
  good as what you wear, ammo restocking, the arcane assistant's Recall
  trips,
  ambushes and a killed mule (the rules for these are unit-tested),
  auto-loot picking an item up, and buying a new mule.
- `BUGS.md` #24: the savefile path buffer (only reachable with an install
  path over about 65 characters).
- Drawing the hot list and the `+` marks in the spell list.
- The client side of auto-aim: `c_get_dir` answering on its own, and
  `cmd_custom` turning the direction into "closest monster". The tests check
  that hot lists turn auto-aim on and off.

## Scenarios

`tests/scenario/*.ps1` play a character on a throwaway server, on real
levels. `harness.ps1` starts the server from a copy of `mangband.cfg` with
`TEST_COMMANDS = true` (its own port, which must be even, and its own empty
save folder; killed at the end), logs a new character in over the real
protocol, and gives helpers: `Test-Cmd` (a `/test ...` command),
`Get-MuleStatus`, `Cmd` (a game command by key, e.g. `X/4`), `Listen`.

`/test` commands (`src/server/test-hooks.c`) set up the world: gold,
invulnerability, a Word of Recall to any depth, stripping or wearing
equipment, items placed near the character as seen or unseen, the mule's
kind, pouch, pack and supplies, and read-outs of the mule, pack, inventory,
floor items and trip report. They only work with `TEST_COMMANDS = true` and
from this machine; a live server never sets it. Levels are generated fresh
each run, so a scenario also meets real monsters and items; if one fails,
`tests/build/<scenario>-scenario.log` has everything the server said.
