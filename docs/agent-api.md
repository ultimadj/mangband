# MAngband agent API (MCP)

Both clients (the Windows `mangclient.exe` and the Node.js web client)
offer the same Model Context Protocol server, so a Claude session can read
the game and steer a character. This file is the contract both follow.

## Safety

- **Off by default.** The executable enables it with `--agent` or
  `[Agent] enabled=1` in its INI; the Node client with `--mcp`.
- **This PC only.** It listens on `127.0.0.1` (default port 18450), never on
  other interfaces. A request whose `Host`/`Origin` is not localhost is
  refused (protects against web pages reaching it through the browser).
- It plays your character with your login: anything it does, you did.

## Transport

MCP "streamable HTTP", JSON responses only (no SSE): `POST /mcp` with one
JSON-RPC 2.0 message; the reply is `application/json`. Notifications get
`202 Accepted`. `GET /mcp` answers `405`. Methods: `initialize`,
`notifications/initialized`, `ping`, `tools/list`, `tools/call`.
Protocol version `2025-03-26`. Add it to Claude Code with:

```
claude mcp add --transport http mangband http://127.0.0.1:18450/mcp
```

## Tools

Results are one `text` content item holding JSON (or plain text for
`get_screen`). Errors set `isError: true`.

| Tool | Arguments | Result |
|---|---|---|
| `get_state` | | `{name, race, class, level, exp, hp, mhp, sp, msp, depth, gold, speed, status:[...], mode, mode_detail, mule:{...}?}` |
| `get_screen` | `{window?: "main"}` | the terminal as text, one line per row |
| `get_messages` | `{count?: 20}` | `{messages:[...]}` newest last |
| `get_inventory` | | `{items:[{slot, letter, name, count}]}` |
| `get_equipment` | | `{items:[{slot, name}]}` |
| `get_map` | `{radius?: 10}` | text of the map around the character (`@` in the middle), plus `{x, y}` |
| `send_keys` | `{keys}` | `{sent}`; `keys` uses `\e` Escape, `\r` Enter, `^X` Ctrl-X, `\\` backslash |
| `chat` | `{text}` | `{sent}`; says it in the game chat (a line starting `/` is a server command) |
| `list_modes` | | `{modes:[{name, description, params}]}` |
| `set_mode` | `{mode, params?}` | `{mode}`; the client runs the mode itself, many times a second |
| `get_mode` | | `{mode, detail, since_ms}` |

## Modes (local autopilot)

Claude is slow; the client is fast. Claude picks a mode, the client plays
it until it finishes, something dangerous happens, or Claude picks another.
Every mode stops (back to `idle`) when HP drops below the mode's
`flee_hp` percent (default 50), and reports why in `mode_detail`.

| Mode | What the client does |
|---|---|
| `idle` | Nothing; the player (or Claude with `send_keys`) is in control |
| `rest` | Rest until HP and SP are full or something appears |
| `explore` | Walk towards the nearest unexplored floor; open doors; stop on monsters or items |
| `collect` | Walk to visible items and pick them up |
| `hunt` | Attack the nearest visible monster (melee, or `params.spell` / `params.ammo`) |
| `descend` | Find a down staircase on the map and take it |
| `flee` | Read Phase Door / quaff Cure; then head for the up stairs |

A client may add modes; `list_modes` is the truth.

## Several characters (Node client)

The Node client can play several characters at once (one per browser tab).
It adds `list_characters` (`{characters:[{name, playing}]}`), and every other
tool takes an optional `character` argument, needed when more than one is
logged in. The Windows client plays one character and ignores it.

## Using it with the Windows client

```
mangclient.exe --agent                 # MCP on 127.0.0.1:18450
mangclient.exe --agent --autologin     # unattended: log in with the saved name/password
```

or in `mangclient.ini`:

```
[Agent]
enabled=1
port=18450
```

The client notes `[Agent] MCP bridge on ...` in its messages when it is on,
and each mode change (`[Agent] explore`, `[Agent] idle: monster 'k' in
view ...`). `get_mode` also reports whether the client is at its command
prompt (`ready`), which modes need: an open menu or prompt pauses them.
