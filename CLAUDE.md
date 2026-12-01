# MAngband (custom-rules fork)

Fork of MAngband: origin `github.com/ultimadj/mangband`, upstream
`github.com/mangband/mangband`. Work happens on `custom-rules`. Sibling
repos: `../mangband-server-config` (the server's config, saves and
`run-server.bat`) and `../mangband-client-config` (our client settings,
`lib/user`). `BUGS.md` is the change log: one numbered row per change.

## Build (Windows): stage updates, never interrupt play

The server and client are often running while we work. Never stop, kill
or restart them to install a build. Build with:

```
powershell -ExecutionPolicy Bypass -File tools\build-staged.ps1            # both
powershell -ExecutionPolicy Bypass -File tools\build-staged.ps1 -Client    # or -Server
```

It builds into `build\staged\` (ignored by git). An exe that isn't
running is copied into the repo root at once. A running one stays staged,
and a hidden watcher (`tools\swap-when-free.ps1`, one per exe) copies it in
as soon as that program exits; `build\staged\swap.log` records each
install. Tell the user which builds are staged. The tests and the client
packager use the staged exe when it is newer, so they test and ship the
new code even before it's installed. Don't edit `run-server.bat` while the
server runs: cmd re-reads batch files as it goes.

Under the hood: the vs2017 projects target toolset v141 but only VS 2022
Build Tools are installed, so builds pass `/p:PlatformToolset=v143` (plus
`/p:Configuration=Release /p:Platform=Win32 /p:SolutionDir=<repo>\build\vs2017\`).

## Test

```
powershell -ExecutionPolicy Bypass -File tests\run-tests.ps1           # all
powershell -ExecutionPolicy Bypass -File tests\run-tests.ps1 -NoSmoke  # unit tests only
```

Build the server first: the smoke test runs `mangband.exe` on port 18396
with its own save folder. Scenarios (`tests/scenario`) play a character on real levels on a throwaway
server with `TEST_COMMANDS = true`; use them to check how features behave in
the dungeon (see `tests/README.md`). Every behaviour change gets a test named after
the behaviour (see `tests/README.md`).

## Agent bridge and other clients

`mangclient.exe --agent` serves an MCP server on `127.0.0.1:18450` for a
Claude session on this PC (`docs/agent-api.md`; off by default). Add it with
`claude mcp add --transport http mangband http://127.0.0.1:18450/mcp`. The
Node.js web client (`../mangband-web`, browser UI, controller, voice, same
MCP tools on port 18451) is a separate repo.

## Versions

Shown as `MAJOR.MINOR.BUILD` (e.g. 2.1.1). Bump `MANGBAND_BUILD` in
`src/common/defines.h` for each release. `CLIENT_VERSION_*` /
`SERVER_VERSION_*` (protocol, and the `V:` lines in `lib/edit/*.txt`)
only change with a new major/minor.

## Distributing the client

Players get the Windows client as a zip in the Google Drive folder
"2026 Mangband Bins" (folder id `1Vq9zZyRfc870vjXALFprCCr_61wIT4kJ`).

1. Bump `MANGBAND_BUILD` if this is a new release, build with
   `tools\build-staged.ps1`, and run the tests.
2. Package it:
   ```
   powershell -ExecutionPolicy Bypass -File dist\client\package-client.ps1
   ```
   This writes `dist\client\out\MAngband-client-<version>.zip` (ignored by
   git) and prints its size and SHA-256. The zip holds a `MAngband` folder:
   `mangclient.exe`, the template `dist\client\mangclient.ini`,
   `dist\client\README.txt` with the version filled in, `lib\pref`,
   `lib\xtra`, `lib\user` from `../mangband-client-config`, and empty
   `lib\bone`, `lib\file`.
   It also copies the zip to `dist\client\out\MAngband-client-latest.zip`,
   which our server offers for download: `WEB_CLIENT_ZIP` in
   `../mangband-server-config/mangband.cfg` points at it, and the server
   opens the file on each request, so the running server serves the new
   client at once with no restart. Check it with
   `curl -sI http://127.0.0.1:18346/client.zip` (the size should match).
   If the server's address, port or zip path ever moves, update
   `WEB_CLIENT_ZIP` (the server reads its config only when it starts).
3. Never ship the repo's own `mangclient.INI`: it holds a real login. The
   script refuses a template that sets `nick`, `pass`, `host` or
   `last_host`.
4. Upload to the Drive folder as `MAngband-client-<version>.zip` (Drive
   connector `create_file`, `parentId` above, content type
   `application/zip`, conversion off, content as a
   `sha256:<hash>:<path>` file reference using the printed hash).
5. Update the download link in the "MAngband Controller Guide" doc
   (https://claude.ai/artifact/6KBhA5ff4nz8bverAzDzEm, Getting started,
   step 2), and its controls if they changed.
6. Old zips: the connector can only trash files it uploaded itself.
   Older ones (e.g. `MAngband-client.zip` from 2026-11-29) have to be
   removed in Drive by hand.

Players who update unzip to a new folder: the zip's `mangclient.ini`
would overwrite the one holding their saved name and password.
